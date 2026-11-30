cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(buddyguard)

target_sources(app PRIVATE
  src/main.c
  src/communication/lora_link.c
  src/communication/ble_presence.c
  src/communication/protocol.c
  src/devices/haptics.c
  src/devices/imu_lsm6dso_fifo.c
  src/communication/lora_sx1262.c
  src/devices/gnss.c
  src/devices/imu.c
  src/devices/imu_detection.c
  src/system/console.c
  src/system/health.c
  src/system/input.c
)
if(CONFIG_BUDDYGUARD_APP_BLE)
  target_sources(app PRIVATE src/communication/ble_app.c)
endif()
if(CONFIG_BUDDYGUARD_FLEET)
  zephyr_include_directories(config)
  target_sources(app PRIVATE src/system/fleet_ota.c)
endif()

target_include_directories(app PRIVATE include)
target_include_directories(app PRIVATE
  ${ZEPHYR_LORAMAC_NODE_MODULE_DIR}/src/radio
  ${ZEPHYR_LORAMAC_NODE_MODULE_DIR}/src/system
  ${ZEPHYR_LORAMAC_NODE_MODULE_DIR}/src/boards
)
