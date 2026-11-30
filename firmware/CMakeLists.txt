cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(buddyguard)

target_sources(app PRIVATE
  src/main.c
  src/communication/link.c
  src/communication/presence.c
  src/communication/protocol.c
  src/drivers/haptics.c
  src/drivers/lsm6dso_fifo.c
  src/drivers/wio_sx1262.c
  src/sensors/gnss.c
  src/sensors/imu.c
  src/sensors/motion.c
  src/system/console.c
  src/system/health.c
  src/system/input.c
)
if(CONFIG_BUDDYGUARD_APP_BLE)
  target_sources(app PRIVATE src/communication/app_ble.c)
endif()
if(CONFIG_BUDDYGUARD_FLEET)
  zephyr_include_directories(config)
  target_sources(app PRIVATE src/system/fleet.c)
endif()

target_include_directories(app PRIVATE include)
target_include_directories(app PRIVATE
  ${ZEPHYR_LORAMAC_NODE_MODULE_DIR}/src/radio
  ${ZEPHYR_LORAMAC_NODE_MODULE_DIR}/src/system
  ${ZEPHYR_LORAMAC_NODE_MODULE_DIR}/src/boards
)
