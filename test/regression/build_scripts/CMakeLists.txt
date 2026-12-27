add_sdl_regression_script(build_scripts
    SCRIPT regress_build_scripts.py
    CASES
        djgpp_dxe_linker_wrapper
        gdk_requested_ref
        release_android_api
        release_library_paths
        stdlib_usage_in_any_path
)
