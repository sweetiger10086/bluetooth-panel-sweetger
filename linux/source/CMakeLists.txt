cmake_minimum_required(VERSION 3.16)
project(bluetooth-panel-sweetger VERSION 1.4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets DBus Network)

add_executable(bluetooth-panel-sweetger
    src/main.cpp
    resources.qrc
)

target_link_libraries(bluetooth-panel-sweetger PRIVATE Qt6::Widgets Qt6::DBus Qt6::Network)
target_compile_options(bluetooth-panel-sweetger PRIVATE -Wall -Wextra)

install(TARGETS bluetooth-panel-sweetger RUNTIME DESTINATION bin)
install(FILES packaging/bluetooth-panel-sweetger.desktop DESTINATION share/applications)
install(FILES packaging/icon.png DESTINATION share/icons/hicolor/256x256/apps RENAME bluetooth-panel-sweetger.png)
install(FILES packaging/bt-admin-helper.sh DESTINATION lib/bluetooth-panel-sweetger PERMISSIONS OWNER_READ OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
install(FILES packaging/repair-bluetooth.sh DESTINATION lib/bluetooth-panel-sweetger PERMISSIONS OWNER_READ OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
install(FILES packaging/install-sudoers.sh DESTINATION lib/bluetooth-panel-sweetger PERMISSIONS OWNER_READ OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
