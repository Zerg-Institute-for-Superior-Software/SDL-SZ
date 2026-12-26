if(SDL_JOYSTICK_DSU)
    set(dsu_test_libs)
    if(WIN32)
        list(APPEND dsu_test_libs ws2_32)
    elseif(HAIKU)
        list(APPEND dsu_test_libs network)
    elseif(QNX)
        list(APPEND dsu_test_libs socket)
    endif()

    add_sdl_regression_test(joystick_dsu
        SOURCES regress_joystick_dsu.c
        LIBRARIES ${dsu_test_libs}
        CASES
            disabled_by_default
            handshake_input_and_spoof_rejection
            reconnect_digital_triggers_multiserver_and_flood
    )
endif()
