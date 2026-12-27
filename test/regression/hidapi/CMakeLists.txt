# The fake devices replace libudev, the kernel and libusb, only their headers are needed.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT HAVE_HIDAPI)
    return()
endif()

if(HAVE_LIBUDEV_H)
    add_sdl_regression_test(hidapi/linux
        SOURCES regress_hidapi_linux.c
        CASES
            ble_feature_report
            usb_feature_report
            info_of_filtered_device
            enumerate_filtered_usages
            device_info_strings
            non_ascii_strings
            manufacturer_from_database
            manufacturer_for_all_usages
            open_out_of_memory
            full_object_table
    )
endif()

if(HAVE_LIBUSB)
    add_sdl_regression_test(hidapi/libusb
        SOURCES regress_hidapi_libusb.c
        CASES
            extra_libusb_devices_hint
            unplug_while_reading
            unplug_between_transfers
            read_data
            open_without_device_list
            indexed_string_without_buffer
            missing_serial_number
            open_out_of_memory
            full_object_table
            read_out_of_memory
            open_without_transfer
            init_without_event_thread
            report_descriptor_out_of_memory
    )
endif()
