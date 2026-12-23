include("${VCPKG_ROOT_DIR}/triplets/community/x64-mingw-static.cmake")

if(PORT STREQUAL "directxtk")
    # TDM-GCC's SAL header provides this annotation as _In_reads_opt_.
    set(VCPKG_C_FLAGS "")
    set(VCPKG_CXX_FLAGS "-D_In_opt_count_=_In_reads_opt_")
endif()
