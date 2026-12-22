set(WOLPER_CROSSHAIR_SOURCES
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/Features/CrosshairDrawing.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/Features/CrosshairOverlay.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/Features/DrawingOverlay.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/ClipboardPicture.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/Drawing.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/EditorKeys.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/InputHints.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/Presets.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/CrosshairBackgrounds.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/CrosshairEditor.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/CrosshairHistory.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/CrosshairState.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/CrosshairShareCode.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/CrosshairProductExtension.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/CrosshairSettings.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/CrosshairUi.cpp")
set(WOLPER_CROSSHAIR_COMPOSITION_SOURCE
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/src/CrosshairProductComposition.cpp")

# Preview backgrounds: assets/maps/<Key>.png becomes resource CROSSHAIR_MAP_<KEY>.
file(GLOB WOLPER_CROSSHAIR_MAPS CONFIGURE_DEPENDS
    "${WOLPER_RUNTIME_ROOT}/products/crosshair/assets/maps/*.png")
set(WOLPER_CROSSHAIR_RESOURCES)
foreach(MAP IN LISTS WOLPER_CROSSHAIR_MAPS)
    get_filename_component(NAME "${MAP}" NAME_WE)
    string(REGEX REPLACE "[^A-Za-z0-9]" "" KEY "${NAME}")
    string(TOUPPER "${KEY}" KEY)
    list(APPEND WOLPER_CROSSHAIR_RESOURCES "CROSSHAIR_MAP_${KEY}=${MAP}")
endforeach()

wolper_add_product(
    TARGET WolperCrosshair OUTPUT WolperCrosshair
    SETTINGS_FILE "crosshair.json" MENU_ID "WolperCrosshairMenu"
    VERSION 5.1.0
    PRODUCT_BIT 1 TAB 1
    PACKAGE WOLPER-CROSSHAIR.tempest ALL_IN_ONE PUBLIC
    COMPOSITION_SOURCE "${WOLPER_CROSSHAIR_COMPOSITION_SOURCE}"
    EXTRA_SOURCES ${WOLPER_CROSSHAIR_SOURCES}
    EXTRA_RESOURCES ${WOLPER_CROSSHAIR_RESOURCES}
    EXTRA_INCLUDE_DIRECTORIES
        "${WOLPER_RUNTIME_ROOT}/products/crosshair")
