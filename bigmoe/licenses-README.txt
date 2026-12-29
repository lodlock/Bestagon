What is in the two files, and which text in this folder belongs to it. Made from the list of files that the compiler read.
This is the developer's own list. No lawyer has reviewed it.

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

Open (more in PROVENANCE.md of Bestagon):
  - Whether earlier contact with Qualcomm's SDK matters, and whether freesched, Halide and lightforge-hvx could publish what they did.
  - What QAIC's licence asks for, and patents.
  - A few lines of ggml go back to htp-ops-lib, which had no licence file when it was read. They reach us under ggml's MIT licence.
  - Whether a macro or small inline function of picolibc is in the library was not checked. Its notices are here in case it is.
  - BigMoeOnEdge's bckp_v1 is marked MIT but names no copyright holder.
