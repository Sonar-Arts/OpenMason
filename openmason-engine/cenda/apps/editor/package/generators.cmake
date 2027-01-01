# Read by cpack for each kind of package (CPACK_PROJECT_CONFIG_FILE). An archive has all in one folder of its own; an installer
# puts it where it says, and its menu entries point there.
if(CPACK_GENERATOR MATCHES "NSIS|DEB|DragNDrop")
    set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY OFF)
endif()
