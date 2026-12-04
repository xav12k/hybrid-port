# Copied into FEX's Source/Tools/HybridRunner by stage 9. Builds our own runner on top of FEXCore.
list(APPEND LIBS FEXCore Common JemallocLibs Threads::Threads LinuxEmulation CommonTools)
add_executable(HybridRunner HybridRunner.cpp VkBridge.cpp winlayer.cpp wl_crt.cpp)
target_include_directories(HybridRunner PRIVATE ${CMAKE_BINARY_DIR}/generated ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HybridRunner PRIVATE ${LIBS})
