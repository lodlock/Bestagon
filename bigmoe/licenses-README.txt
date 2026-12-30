What is in the two files, and which text in this folder belongs to it. Made from the list of files that the compiler read.

libbestagon-bigmoe-server.so
  BigMoeOnEdge, changed (what was changed: ../manifest.json, "server")    BigMoeOnEdge-LICENSE (Apache-2.0)
  llama.cpp and ggml, changed                                              llama.cpp-LICENSE (MIT)
  cpp-httplib, JSON for Modern C++, Wuffs, Monocypher                      BigMoeOnEdge-THIRD_PARTY_LICENSES. It also lists parts of other
                                                                           programs that are not in here: fonts, web UI, Vulkan, OpenCL, CUDA, iOS
  JSON for Modern C++: parts by other authors                              llama.cpp-vendor/json-AUTHORS (marked MIT there)
  xxHash; rotate-bits; SHA-256 by Igor Pavlov (public domain)              llama.cpp-vendor/
  SHA-1 by Steve Reid, subprocess.h (public domain); miniaudio (MIT-0)     no text needed
  code adapted from Pillow, YaRN, Arm Optimized Routines, ggllm.cpp        Bestagon-third-party/llama.cpp-adapted-code.txt
  Android's start-up code and C headers                                    Android-NDK/sysroot-NOTICE
  libc++, libc++abi, libunwind, compiler-rt                                Android-NDK/toolchain-NOTICE

libbestagon-bigmoe-htp-v81.so
  ggml's Hexagon code, changed (what was changed: ../manifest.json)        llama.cpp-LICENSE (MIT)
  seven functions of LLVM's compiler-rt                                    Bestagon-third-party/LLVM-compiler-rt-LICENSE.txt
  picolibc: headers only, no compiled file                                 picolibc-NOTICES.txt

both
  Bestagon                                                                 Bestagon-LICENSE (MIT), Bestagon-NOTICE
  fastrpc headers; declarations after Halide, tinygrad, lightforge-hvx,    Bestagon-third-party/
  freesched and QAIC

Where each declaration comes from: PROVENANCE.md of Bestagon.
