# Same as vcpkg's own triplet, but release libraries only. The C++ runtime is linked in: this part
# runs inside the game, where a mod may have put an old msvcp140.dll beside Vampire.exe.
set(VCPKG_TARGET_ARCHITECTURE x86)
set(VCPKG_CRT_LINKAGE static)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_BUILD_TYPE release)
