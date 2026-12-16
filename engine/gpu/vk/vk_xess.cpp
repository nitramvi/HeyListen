// (HeyListen, Claude 15/12) Intel XeSS-SR, one of the temporal upscaler's engines (vk_temporal.h; vk_xess.h). The frame
// chain it draws with is vk_temporal.cpp's, as FSR 4's and DLSS's: the colour as the game's network samples it (LDR,
// perceptual), the depth (not reversed), the motion in render pixels towards the frame before, and the camera jitter. It
// follows the XeSS SDK's Vulkan API (third_party/xess/xess_vk.h, MIT): the inputs in SHADER_READ_ONLY_OPTIMAL, the output in
// GENERAL, recorded into the chain's command buffer. First written for Lichii (lichii-arc vk_xess_upscaler.cpp /
// xess_runtime.cpp), GPL-3.0-or-later.
//
// The Upscaler row's Intel XeSS (upscaler_rows.h XESS: a slot of its own on the chain, vk_temporal.cpp engine_of). Intel's libxess.dll is looked for in
// RX_VK_XESS_DIR, the executable's folder, then the game folder. RX_VK_XESS_JITTER_SCALE / RX_VK_XESS_VELOCITY_SCALE="x,y":
// the signs of the jitter and the motion as XeSS reads them (default 1,1). RX_VK_XESS_QUALITY=100..106: a fixed quality
// setting instead of the one whose input range holds the render size.
#include "vk_xess.h"

#ifdef _WIN32   // (Intel ships libxess.dll for Windows only: elsewhere the stubs at the end say XeSS is not here)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "vk_paths.h"
#include "vk_temporal.h"
#include "vk_texture.h"
#include "vk_internal.h"
#include "vk_draw.h"   // (extern_guarded_compute / shader_module)
#include "shaders/xess_auto_mask_comp_spv.h"

#include "../../third_party/xess/xess_vk.h"

#include "vk_work.h"   // (after the others: the barriers here count as work for full_barrier)

namespace mkwvk {

namespace {

int env_int(const char* name, int unset) {
    const char* e = getenv(name);
    return e && *e ? atoi(e) : unset;
}

void env_pair(const char* name, float out[2]) {
    out[0] = out[1] = 1.0f;
    if (const char* e = getenv(name); e && *e) {
        char* end = nullptr;
        out[0] = strtof(e, &end);
        out[1] = end && *end == ',' ? strtof(end + 1, nullptr) : out[0];
    }
}

/// Intel's library, loaded once
struct Library {
    std::mutex mu;
    bool tried = false, ok = false;
    bool device_ready = false;   // (the device was made with XeSS's extensions and features)
    HMODULE lib = nullptr;
    char version[32] = "?";
    decltype(&xessGetVersion) get_version = nullptr;
    decltype(&xessVKGetRequiredInstanceExtensions) instance_extensions = nullptr;
    decltype(&xessVKGetRequiredDeviceExtensions) device_extensions = nullptr;
    decltype(&xessVKGetRequiredDeviceFeatures) device_features = nullptr;
    decltype(&xessVKCreateContext) create = nullptr;
    decltype(&xessVKInit) init = nullptr;
    decltype(&xessVKExecute) execute = nullptr;
    decltype(&xessDestroyContext) destroy = nullptr;
    decltype(&xessSetLoggingCallback) set_logging = nullptr;
    decltype(&xessIsOptimalDriver) optimal_driver = nullptr;
    decltype(&xessSetJitterScale) set_jitter_scale = nullptr;
    decltype(&xessSetVelocityScale) set_velocity_scale = nullptr;
    decltype(&xessGetOptimalInputResolution) input_range = nullptr;
    decltype(&xessGetIntelXeFXVersion) xefx_version = nullptr;
    VkPipelineCache cache = VK_NULL_HANDLE;   // (XeSS's pipelines, kept for the next context's xessVKInit)
    size_t cache_saved = 0;                    // ((heylisten-arc) the size of the data last read from or written to the file)
};
// (never destroyed: Hookshot leaves through ExitProcess with the device alive, as vk_fsr4.cpp's lib())
Library& lib() {
    static Library& l = *new Library;
    return l;
}

std::vector<std::string> library_dirs() {
    std::vector<std::string> d;
    if (const char* e = getenv("RX_VK_XESS_DIR"); e && *e) d.emplace_back(e);
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, exe, MAX_PATH);
    if (n && n < MAX_PATH) {
        std::string s(exe, n);
        d.push_back(s.substr(0, s.find_last_of("\\/")));
    }
    n = game_module_path(exe, MAX_PATH);
    if (n && n < MAX_PATH) {
        std::string s(exe, n);
        s = s.substr(0, s.find_last_of("\\/"));
        if (d.empty() || d.back() != s) d.push_back(s);
    }
    return d;
}

template <class F>
bool get(F& f, const char* name) {
    f = (F)(void*)GetProcAddress(lib().lib, name);
    if (!f) logf("vk: XeSS: libxess.dll lacks %s", name);
    return f != nullptr;
}

bool load() {
    Library& l = lib();
    std::lock_guard lk(l.mu);
    if (l.tried) return l.ok;
    l.tried = true;
    std::string where;
    for (const std::string& dir : library_dirs()) {
        where += (where.empty() ? "" : ", ") + dir;
        const std::string path = dir + "\\libxess.dll";
        if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        l.lib = LoadLibraryExA(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!l.lib) {
            logf("vk: XeSS: %s not loaded (Windows error %lu)", path.c_str(), (unsigned long)GetLastError());
            continue;
        }
        logf("vk: XeSS: %s", path.c_str());
        break;
    }
    if (!l.lib) {
        logf("vk: XeSS: no libxess.dll in %s", where.c_str());
        return false;
    }
    bool all = get(l.get_version, "xessGetVersion");
    all &= get(l.instance_extensions, "xessVKGetRequiredInstanceExtensions");
    all &= get(l.device_extensions, "xessVKGetRequiredDeviceExtensions");
    all &= get(l.device_features, "xessVKGetRequiredDeviceFeatures");
    all &= get(l.create, "xessVKCreateContext");
    all &= get(l.init, "xessVKInit");
    all &= get(l.execute, "xessVKExecute");
    all &= get(l.destroy, "xessDestroyContext");
    all &= get(l.set_logging, "xessSetLoggingCallback");
    all &= get(l.optimal_driver, "xessIsOptimalDriver");
    all &= get(l.set_jitter_scale, "xessSetJitterScale");
    all &= get(l.set_velocity_scale, "xessSetVelocityScale");
    all &= get(l.input_range, "xessGetOptimalInputResolution");
    get(l.xefx_version, "xessGetIntelXeFXVersion");   // (optional: says whether the XMX path runs)
    if (!all) return false;
    xess_version_t v{};
    if (l.get_version(&v) == XESS_RESULT_SUCCESS) snprintf(l.version, sizeof l.version, "%u.%u.%u", v.major, v.minor, v.patch);
    l.ok = true;
    return true;
}

void on_message(const char* message, xess_logging_level_t level) {
    logf("vk: XeSS: Intel's %s: %s", level >= XESS_LOGGING_LEVEL_ERROR ? "error" : "warning", message ? message : "");
}

/// A context made and initialized for one output size and quality: the render size may move within [min, max]
struct Context {
    xess_context_handle_t context = nullptr;
    uint32_t width = 0, height = 0;
    xess_quality_settings_t quality = XESS_QUALITY_SETTING_ULTRA_QUALITY;
    xess_2d_t min{}, max{};
    bool masked = false;   // ((heylisten-arc) made with the responsive mask: every execute passes one)
    ~Context() {
        if (context) lib().destroy(context);
    }
};

/// ((heylisten-arc, from Lichii-arc's LICHII_OOT_AUTO_MASK) The automatic responsive mask: the motion the chain makes covers the
/// camera and the skinned actors, not a thrown rock, an arrow or a fast effect, and XeSS smeared their history into trails. A
/// compute pass (shaders/xess_auto_mask.comp) marks what changed more than the motion explains; XeSS trusts this frame there.
/// RX_VK_XESS_MASK=0: off; 1: luma; 2 (default): perceptual, as Lichii's mode 2. RX_VK_XESS_MASK_THRESHOLD (0.04 by default)
struct MaskImage {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
};
struct Mask {
    bool tried = false, ok = false;
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkSampler point = VK_NULL_HANDLE;
    MaskImage mask, history[2];
    uint32_t w = 0, h = 0;
    int cur = 0;            // (the history image that holds last frame's colour)
    bool history_ok = false;
};
int mask_mode() {
    static const int v = [] {
        const int m = env_int("RX_VK_XESS_MASK", 2);
        return m < 0 || m > 2 ? 2 : m;
    }();
    return v;
}
struct State {
    std::shared_ptr<Context> context;
    uint32_t in_w = 0, in_h = 0;
    uint64_t evals = 0;
    int told_resets = 0;
    bool reset_next = false;   // (a new context: no history)
    Mask m;
};
State& st() {
    static State& s = *new State;
    return s;
}

void mask_image_drop(MaskImage& i) {
    if (!i.image) return;
    MaskImage old = i;
    temporal_later([old]() mutable {
        if (old.view) vkDestroyImageView(dev.device, old.view, nullptr);
        destroy_image(old.image, old.memory);
    });
    i = MaskImage{};
}
bool mask_image_make(MaskImage& i, VkFormat format, uint32_t w, uint32_t h) {
    mask_image_drop(i);
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D, ci.format = format, ci.extent = {w, h, 1}, ci.mipLevels = 1, ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT, ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!create_image(ci, i.image, i.memory, false)) return i.image = VK_NULL_HANDLE, false;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = i.image, vi.viewType = VK_IMAGE_VIEW_TYPE_2D, vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    return vkCreateImageView(dev.device, &vi, nullptr, &i.view) == VK_SUCCESS;
}
/// The pass's pipeline, once: false (and the mask off for the session) when it cannot be made here
bool mask_pipeline(Mask& m) {
    if (m.tried) return m.ok;
    m.tried = true;
    if (!dev.push_descriptor || !vkCmdPushDescriptorSetKHR) {
        logf("vk: XeSS: no automatic mask (the device lacks push descriptors)");
        return false;
    }
    const VkDescriptorSetLayoutBinding b[6] = {
        {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {5, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    li.bindingCount = 6, li.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev.device, &li, nullptr, &m.set) != VK_SUCCESS) return false;
    const VkPushConstantRange pr{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 1, pi.pSetLayouts = &m.set, pi.pushConstantRangeCount = 1, pi.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(dev.device, &pi, nullptr, &m.layout) != VK_SUCCESS) return false;
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = sizeof XESS_AUTO_MASK_COMP_SPV, mi.pCode = XESS_AUTO_MASK_COMP_SPV;
    VkShaderModule mod = VK_NULL_HANDLE;
    if (extern_guarded_shader_module(&mi, &mod) != VK_SUCCESS) return false;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, "main", nullptr};
    ci.layout = m.layout;
    const VkResult r = extern_guarded_compute(VK_NULL_HANDLE, &ci, &m.pipeline);
    vkDestroyShaderModule(dev.device, mod, nullptr);
    if (r != VK_SUCCESS) {
        logf("vk: XeSS: the automatic mask's pipeline was not made (%d): no mask", (int)r);
        return false;
    }
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_NEAREST, si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(dev.device, &si, nullptr, &m.point) != VK_SUCCESS) return false;
    logf("vk: XeSS: automatic responsive mask on (%s, RX_VK_XESS_MASK=0: off)", mask_mode() == 2 ? "perceptual" : "luma");
    return m.ok = true;
}
/// The mask's images for inputs of w x h (made again when that changes; the history starts empty then)
bool mask_images(Mask& m, uint32_t w, uint32_t h) {
    if (m.mask.image && m.w == w && m.h == h) return true;
    m.w = w, m.h = h, m.history_ok = false, m.cur = 0;
    bool ok = mask_image_make(m.mask, VK_FORMAT_R16_SFLOAT, w, h);
    ok = ok && mask_image_make(m.history[0], VK_FORMAT_R16G16B16A16_SFLOAT, w, h);
    ok = ok && mask_image_make(m.history[1], VK_FORMAT_R16G16B16A16_SFLOAT, w, h);
    if (!ok) {
        logf("vk: XeSS: the automatic mask's images (%ux%u) were not made: no mask", w, h);
        mask_image_drop(m.mask), mask_image_drop(m.history[0]), mask_image_drop(m.history[1]);
        m.ok = false;
    }
    return ok;
}

const char* quality_name(xess_quality_settings_t q) {
    switch (q) {
    case XESS_QUALITY_SETTING_ULTRA_PERFORMANCE: return "Ultra Performance";
    case XESS_QUALITY_SETTING_PERFORMANCE: return "Performance";
    case XESS_QUALITY_SETTING_BALANCED: return "Balanced";
    case XESS_QUALITY_SETTING_QUALITY: return "Quality";
    case XESS_QUALITY_SETTING_ULTRA_QUALITY: return "Ultra Quality";
    case XESS_QUALITY_SETTING_ULTRA_QUALITY_PLUS: return "Ultra Quality Plus";
    case XESS_QUALITY_SETTING_AA: return "Native AA";
    default: return "?";
    }
}

bool holds(const xess_2d_t& min, const xess_2d_t& max, uint32_t w, uint32_t h) {
    return w >= min.x && w <= max.x && h >= min.y && h <= max.y;
}

bool xess_disk_cache_on() {
    static const bool on = !getenv("RX_VK_XESS_DISK_CACHE") || atoi(getenv("RX_VK_XESS_DISK_CACHE")) != 0;
    return on;
}
std::string xess_cache_path() {
    char exe[MAX_PATH];
    const DWORD n = game_module_path(exe, MAX_PATH);
    std::string dir(exe, n);
    return dir.substr(0, dir.find_last_of("\\/") + 1) + "xess_vk_pipelines.bin";
}
std::vector<uint8_t> xess_cache_read() {
    std::vector<uint8_t> data;
    if (FILE* f = fopen(xess_cache_path().c_str(), "rb")) {
        _fseeki64(f, 0, SEEK_END);
        const int64_t sz = _ftelli64(f);
        _fseeki64(f, 0, SEEK_SET);
        if (sz > 32 && sz < (int64_t)1 << 30) {
            data.resize((size_t)sz);
            if (fread(data.data(), 1, data.size(), f) != data.size()) data.clear();
        }
        fclose(f);
    }
    if (data.size() >= 32) {   // (the header: this device and driver only)
        uint32_t head_size, version, vendor, device;
        std::memcpy(&head_size, data.data(), 4), std::memcpy(&version, data.data() + 4, 4);
        std::memcpy(&vendor, data.data() + 8, 4), std::memcpy(&device, data.data() + 12, 4);
        if (head_size < 32 || head_size > data.size() || version != VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
            vendor != dev.props.vendorID || device != dev.props.deviceID ||
            std::memcmp(data.data() + 16, dev.props.pipelineCacheUUID, VK_UUID_SIZE))
            data.clear();
    } else {
        data.clear();
    }
    return data;
}
void xess_cache_write(Library& l) {
    size_t n = 0;
    if (vkGetPipelineCacheData(dev.device, l.cache, &n, nullptr) != VK_SUCCESS || !n || n == l.cache_saved) return;
    std::vector<uint8_t> data(n);
    if (vkGetPipelineCacheData(dev.device, l.cache, &n, data.data()) != VK_SUCCESS) return;
    const std::string path = xess_cache_path(), tmp = path + ".tmp";
    if (FILE* f = fopen(tmp.c_str(), "wb")) {
        const bool ok = fwrite(data.data(), 1, n, f) == n;
        fclose(f);
        if (ok && MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            l.cache_saved = n;
            logf("vk: XeSS: its pipeline cache written (%zu KB)", n >> 10);
            return;
        }
    }
    remove(tmp.c_str());
}

/// A context for outputs of ow x oh whose input range holds rw x rh (XeSS's own scale factors), or nullptr
std::shared_ptr<Context> make_context(uint32_t rw, uint32_t rh, uint32_t ow, uint32_t oh) {
    Library& l = lib();
    auto c = std::make_shared<Context>();
    const auto t0 = std::chrono::steady_clock::now();
    if (l.create(dev.instance, dev.physical, dev.device, &c->context) != XESS_RESULT_SUCCESS || !c->context) {
        logf("vk: XeSS: xessVKCreateContext failed");
        c->context = nullptr;
        return nullptr;
    }
    l.set_logging(c->context, XESS_LOGGING_LEVEL_WARNING, &on_message);
    const xess_2d_t out{ow, oh};
    static const int fixed = env_int("RX_VK_XESS_QUALITY", 0);
    const xess_quality_settings_t order[] = {XESS_QUALITY_SETTING_AA, XESS_QUALITY_SETTING_ULTRA_QUALITY_PLUS,
                                             XESS_QUALITY_SETTING_ULTRA_QUALITY, XESS_QUALITY_SETTING_QUALITY,
                                             XESS_QUALITY_SETTING_BALANCED, XESS_QUALITY_SETTING_PERFORMANCE,
                                             XESS_QUALITY_SETTING_ULTRA_PERFORMANCE};
    bool found = false;
    float best_gap = 1e9f;
    for (xess_quality_settings_t q : order) {
        if (fixed && q != (xess_quality_settings_t)fixed) continue;
        xess_2d_t opt{}, mn{}, mx{};
        if (l.input_range(c->context, &out, q, &opt, &mn, &mx) != XESS_RESULT_SUCCESS) continue;
        if (holds(mn, mx, rw, rh) || fixed) {
            c->quality = q, c->min = mn, c->max = mx, found = true;
            break;
        }
        // (none holds it: the nearest optimal size)
        const float gap = fabsf((float)opt.x - (float)rw);
        if (gap < best_gap) best_gap = gap, c->quality = q, c->min = mn, c->max = mx;
    }
    if (!found)
        logf("vk: XeSS: no quality takes %ux%u into %ux%u; %s (input %ux%u..%ux%u)", rw, rh, ow, oh, quality_name(c->quality),
             c->min.x, c->min.y, c->max.x, c->max.y);
    if (!l.cache) {
        // ((heylisten-arc) XeSS's pipelines kept on disk, xess_vk_pipelines.bin beside the game: made from nothing at every start,
        // xessVKInit took 3.4 s of the first frame of play on the Arc 140V. Data of another device or driver is left out.
        // RX_VK_XESS_DISK_CACHE=0: not read or written)
        std::vector<uint8_t> data;
        if (xess_disk_cache_on()) data = xess_cache_read();
        VkPipelineCacheCreateInfo pc{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        pc.initialDataSize = data.size(), pc.pInitialData = data.empty() ? nullptr : data.data();
        if (vkCreatePipelineCache(dev.device, &pc, nullptr, &l.cache) != VK_SUCCESS) {
            pc.initialDataSize = 0, pc.pInitialData = nullptr;
            if (vkCreatePipelineCache(dev.device, &pc, nullptr, &l.cache) != VK_SUCCESS) l.cache = VK_NULL_HANDLE;
        }
        if (!data.empty()) logf("vk: XeSS: its pipeline cache read (%zu KB)", data.size() >> 10);
        l.cache_saved = data.size();
    }
    xess_vk_init_params_t p{};
    p.outputResolution = out;
    p.qualitySetting = c->quality;
    p.initFlags = XESS_INIT_FLAG_LDR_INPUT_COLOR;   // (tonemapped colour, standard depth, render-size motion in pixels)
    c->masked = mask_mode() != 0 && mask_pipeline(st().m);
    if (c->masked) p.initFlags |= XESS_INIT_FLAG_RESPONSIVE_PIXEL_MASK;   // (then a mask at every execute: evaluate)
    p.creationNodeMask = 1, p.visibleNodeMask = 1;
    p.pipelineCache = l.cache;
    const xess_result_t r = l.init(c->context, &p);
    if (r != XESS_RESULT_SUCCESS) {
        logf("vk: XeSS: xessVKInit %ux%u (%s) failed (%d)", ow, oh, quality_name(c->quality), (int)r);
        return nullptr;
    }
    if (l.cache && xess_disk_cache_on()) xess_cache_write(l);
    float js[2], vs[2];
    env_pair("RX_VK_XESS_JITTER_SCALE", js);
    env_pair("RX_VK_XESS_VELOCITY_SCALE", vs);
    l.set_jitter_scale(c->context, js[0], js[1]);
    l.set_velocity_scale(c->context, vs[0], vs[1]);
    c->width = ow, c->height = oh;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    xess_version_t xefx{};
    const bool xmx = l.xefx_version && l.xefx_version(c->context, &xefx) == XESS_RESULT_SUCCESS;
    logf("vk: XeSS %s: made for %ux%u, %s (input %ux%u..%ux%u), %s, %.0f ms (frame %llu; jitter scale %g,%g, motion %g,%g)%s",
         l.version, ow, oh, quality_name(c->quality), c->min.x, c->min.y, c->max.x, c->max.y, xmx ? "XMX path" : "DP4a path", ms,
         (unsigned long long)texture_frame_no(), js[0], js[1], vs[0], vs[1],
         l.optimal_driver(c->context) == XESS_RESULT_SUCCESS ? "" : "; the driver is older than XeSS recommends");
    return c;
}

xess_vk_image_view_info view(const TemporalImage& im, uint32_t w, uint32_t h) {
    xess_vk_image_view_info v{};
    v.imageView = im.view;
    v.image = im.image;
    v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    v.format = im.format;
    v.width = w;
    v.height = h;
    return v;
}

VkImageMemoryBarrier2 barrier(VkImage image, VkAccessFlags2 src, VkAccessFlags2 dst, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = src, b.dstAccessMask = dst, b.oldLayout = from, b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image, b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    return b;
}
void barriers(VkCommandBuffer cmd, const VkImageMemoryBarrier2* b, uint32_t n) {
    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.imageMemoryBarrierCount = n, di.pImageMemoryBarriers = b;
    vkCmdPipelineBarrier2(cmd, &di);
}

// ---- the engine (vk_temporal.h TemporalEngine) ----

bool start() {
    if (!xess_active()) {
        logf("vk: XeSS: cannot run here (%s)", lib().ok ? "the device was made without its extensions" : "no library");
        return false;
    }
    return true;
}

void release() {
    State& s = st();
    if (!s.context) return;
    std::shared_ptr<Context> old = std::move(s.context);
    temporal_later([old] {});   // (destroyed a few frames on: recorded work may still use it)
    s.context.reset();
}

int prepare(VkCommandBuffer, uint32_t rw, uint32_t rh, uint32_t ow, uint32_t oh, uint32_t* in_w, uint32_t* in_h, const char** why) {
    State& s = st();
    int made = 1;
    if (!s.context || s.context->width != ow || s.context->height != oh || !holds(s.context->min, s.context->max, rw, rh)) {
        if (s.context) logf("vk: XeSS: made again for %ux%u -> %ux%u", rw, rh, ow, oh);
        release();
        s.context = make_context(rw, rh, ow, oh);
        if (!s.context) return *why = "XeSS was not made", -1;
        s.in_w = s.in_h = 0;
        s.reset_next = true;
        made = 2;
    }
    s.in_w = std::min(std::max(s.in_w, rw), ow), s.in_h = std::min(std::max(s.in_h, rh), oh);
    *in_w = s.in_w, *in_h = s.in_h;
    return made;
}

bool evaluate(VkCommandBuffer cmd, const TemporalFrame& f) {
    State& s = st();
    Library& l = lib();
    constexpr VkImageLayout G = VK_IMAGE_LAYOUT_GENERAL, R = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    constexpr VkAccessFlags2 any = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    const VkImageMemoryBarrier2 in[4] = {barrier(f.color.image, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT, G, R),
                                         barrier(f.depth.image, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT, G, R),
                                         barrier(f.motion.image, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT, G, R),
                                         barrier(f.output.image, any, any, G, G)};
    barriers(cmd, in, 4);

    xess_vk_execute_params_t p{};
    if (s.context->masked) {   // ((heylisten-arc) the automatic responsive mask, before XeSS reads it)
        Mask& m = s.m;
        const bool fresh = !m.mask.image || m.w != f.color.width || m.h != f.color.height;
        if (!mask_images(m, f.color.width, f.color.height)) {
            const VkImageMemoryBarrier2 back[4] = {barrier(f.color.image, VK_ACCESS_2_SHADER_READ_BIT, any, R, G),
                                                   barrier(f.depth.image, VK_ACCESS_2_SHADER_READ_BIT, any, R, G),
                                                   barrier(f.motion.image, VK_ACCESS_2_SHADER_READ_BIT, any, R, G),
                                                   barrier(f.output.image, any, any, G, G)};
            barriers(cmd, back, 4);
            release();   // (made again without the mask at the next prepare: mask_pipeline's ok is off now)
            return false;
        }
        constexpr VkImageLayout U = VK_IMAGE_LAYOUT_UNDEFINED;
        const MaskImage& prev = m.history[m.cur];
        const MaskImage& next = m.history[m.cur ^ 1];
        const VkImageMemoryBarrier2 pre[3] = {barrier(m.mask.image, any, VK_ACCESS_2_SHADER_WRITE_BIT, fresh ? U : G, G),
                                              barrier(prev.image, any, VK_ACCESS_2_SHADER_READ_BIT, fresh ? U : G, G),
                                              barrier(next.image, any, VK_ACCESS_2_SHADER_WRITE_BIT, fresh ? U : G, G)};
        barriers(cmd, pre, 3);
        const VkDescriptorImageInfo ii[6] = {{VK_NULL_HANDLE, f.color.view, R},   {VK_NULL_HANDLE, prev.view, G},
                                             {VK_NULL_HANDLE, f.motion.view, R},  {VK_NULL_HANDLE, m.mask.view, G},
                                             {VK_NULL_HANDLE, next.view, G},      {m.point, VK_NULL_HANDLE, U}};
        const VkDescriptorType types[6] = {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                                           VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                           VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER};
        VkWriteDescriptorSet w[6];
        for (uint32_t i = 0; i < 6; i++) {
            w[i] = VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w[i].dstBinding = i, w[i].descriptorCount = 1, w[i].descriptorType = types[i], w[i].pImageInfo = &ii[i];
        }
        static const uint32_t threshold = [] {
            const char* e = getenv("RX_VK_XESS_MASK_THRESHOLD");
            const float t = e && *e ? (float)atof(e) : 0.04f;
            return (uint32_t)std::clamp(t * 1000.0f, 1.0f, 1000.0f);
        }();
        const uint32_t pc[4] = {f.render_w, f.render_h,
                                (m.history_ok && !f.reset && !s.reset_next ? 1u : 0u) | (mask_mode() == 2 ? 4u : 0u) | threshold << 8, 0};
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m.pipeline);
        vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m.layout, 0, 6, w);
        vkCmdPushConstants(cmd, m.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 16, pc);
        vkCmdDispatch(cmd, (f.render_w + 7) / 8, (f.render_h + 7) / 8, 1);
        note_work();
        const VkImageMemoryBarrier2 post[2] = {barrier(m.mask.image, VK_ACCESS_2_SHADER_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT, G, G),
                                               barrier(next.image, VK_ACCESS_2_SHADER_WRITE_BIT, VK_ACCESS_2_SHADER_READ_BIT, G, G)};
        barriers(cmd, post, 2);
        m.cur ^= 1, m.history_ok = true;
        xess_vk_image_view_info mv{};
        mv.imageView = m.mask.view, mv.image = m.mask.image;
        mv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        mv.format = VK_FORMAT_R16_SFLOAT, mv.width = m.w, mv.height = m.h;
        p.responsivePixelMaskTexture = mv;
    }
    p.colorTexture = view(f.color, f.color.width, f.color.height);
    p.velocityTexture = view(f.motion, f.motion.width, f.motion.height);
    p.depthTexture = view(f.depth, f.depth.width, f.depth.height);
    p.outputTexture = view(f.output, f.output.width, f.output.height);
    p.jitterOffsetX = f.jitter[0];   // (render pixels, as the projection was offset: the same as DLSS's and FSR's)
    p.jitterOffsetY = f.jitter[1];
    p.exposureScale = 1.0f;
    p.resetHistory = (f.reset || s.reset_next) ? 1 : 0;
    p.inputWidth = f.render_w;
    p.inputHeight = f.render_h;
    const xess_result_t r = l.execute(s.context->context, cmd, &p);
    note_work();
    s.reset_next = false;

    const VkImageMemoryBarrier2 out[4] = {barrier(f.color.image, VK_ACCESS_2_SHADER_READ_BIT, any, R, G),
                                          barrier(f.depth.image, VK_ACCESS_2_SHADER_READ_BIT, any, R, G),
                                          barrier(f.motion.image, VK_ACCESS_2_SHADER_READ_BIT, any, R, G),
                                          barrier(f.output.image, any, any, G, G)};
    barriers(cmd, out, 4);
    if (r != XESS_RESULT_SUCCESS) {
        logf("vk: XeSS: xessVKExecute failed (%d)", (int)r);
        return false;
    }
    if (s.evals++ == 0 || (f.reset && s.told_resets < 40))
        s.told_resets++, logf("vk: XeSS: %ux%u -> %ux%u, jitter %+.3f %+.3f px%s", f.render_w, f.render_h, f.output.width,
                              f.output.height, f.jitter[0], f.jitter[1], f.reset ? " (history reset)" : "");
    return true;
}

uint64_t memory() { return 0; }

const TemporalEngine kEngine{"Intel XeSS", "XeSS", start, prepare, evaluate, release, memory, nullptr};

}  // namespace

bool xess_requested() {   // (16/12: on unless RX_VK_XESS=0; it then runs only where the Upscaler row chooses it)
    static const bool asked = env_int("RX_VK_XESS", 1) != 0;
    return asked;
}

bool xess_active() { return xess_requested() && lib().ok && lib().device_ready; }

void xess_device_extensions(std::vector<const char*>& want, const std::vector<VkExtensionProperties>& all) {
    if (!xess_requested() || !load()) return;
    Library& l = lib();
    uint32_t ni = 0, min_api = 0;
    const char* const* inames = nullptr;
    if (l.instance_extensions(&ni, &inames, &min_api) == XESS_RESULT_SUCCESS) {
        std::string names;
        for (uint32_t i = 0; i < ni; i++) names += std::string(i ? ", " : "") + inames[i];
        logf("vk: XeSS: its instance wants Vulkan %u.%u and %s", VK_API_VERSION_MAJOR(min_api), VK_API_VERSION_MINOR(min_api),
             names.empty() ? "no extensions" : names.c_str());
    }
    uint32_t n = 0;
    const char* const* names = nullptr;
    if (l.device_extensions(dev.instance, dev.physical, &n, &names) != XESS_RESULT_SUCCESS) {
        logf("vk: XeSS: its device extensions could not be listed: off");
        return;
    }
    std::string list, missing;
    for (uint32_t i = 0; i < n; i++) {
        list += std::string(list.empty() ? "" : ", ") + names[i];
        bool has = false;
        for (const auto& e : all) has |= !strcmp(e.extensionName, names[i]);
        if (!has) missing += std::string(missing.empty() ? "" : ", ") + names[i];
    }
    if (!missing.empty()) {
        logf("vk: XeSS: the device lacks %s: off", missing.c_str());
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        bool dup = false;
        for (const char* w : want) dup |= !strcmp(w, names[i]);
        if (!dup) want.push_back(names[i]);
    }
    l.device_ready = true;   // (until the features: xess_device_features)
    logf("vk: XeSS %s: device extensions %s", l.version, list.empty() ? "none" : list.c_str());
}

const void* xess_device_features(const void* next) {
    Library& l = lib();
    if (!xess_requested() || !l.ok || !l.device_ready) return next;
    void* chain = const_cast<void*>(next);
    if (l.device_features(dev.instance, dev.physical, &chain) != XESS_RESULT_SUCCESS) {
        logf("vk: XeSS: its device features could not be added: off");
        l.device_ready = false;
        return next;
    }
    logf("vk: XeSS: device features added");
    return chain;
}

const TemporalEngine* xess_engine() { return &kEngine; }

}  // namespace mkwvk

#else   // !_WIN32

namespace mkwvk {
bool xess_requested() { return false; }
bool xess_active() { return false; }
void xess_device_extensions(std::vector<const char*>&, const std::vector<VkExtensionProperties>&) {}
const void* xess_device_features(const void* next) { return next; }
const TemporalEngine* xess_engine() { return nullptr; }
}  // namespace mkwvk

#endif
