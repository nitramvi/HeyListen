#!/bin/bash
cd /e/OOT/scratch-b2-g1d/oracle
export TMP=E:/OOT/scratch-b2-g1d TEMP=E:/OOT/scratch-b2-g1d; TC=/e/OOT/rl-devbuild/tools/llvm-mingw/bin; CXX=$TC/x86_64-w64-mingw32-clang++
NAT=/e/OOT/HeyListen-wt/b2-g1d/engine/native
$CXX -std=c++20 -O1 -march=native -ffp-contract=off $EXTRA -I$NAT/include -c $NAT/src/bridge/ContactJac.cpp -o cj.o 2>&1 | head -20
$CXX -std=c++20 -O1 -march=native -ffp-contract=off -I$NAT/include -c jac_diff.cpp -o jd.o 2>&1 | head -20
$CXX jd.o cj.o f_oracle.o ctxinfo.o stubs.o suyu.o -o jac_diff.exe 2>&1 | head -20
