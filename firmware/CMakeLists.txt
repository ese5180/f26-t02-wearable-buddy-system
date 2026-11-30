cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(buddyguard)
if(CONFIG_BUDDYGUARD_APP_BLE)
  target_sources(app PRIVATE src/communication/ble/app_ble.c src/console/ble_admin.c)
endif()
if(CONFIG_BUDDYGUARD_WIFI)
  target_sources(app PRIVATE src/fleet/wifi_fleet.c)
endif()
if(CONFIG_BUDDYGUARD_FLEET)
  zephyr_include_directories(config)
  target_sources(app PRIVATE src/fleet/fleet.c)
endif()
if(CONFIG_BUDDYGUARD_GNSS)
  target_sources(app PRIVATE src/drivers/l76k.c)
endif()
target_sources(app PRIVATE
  src/main.c
  src/actuators/haptics.c
  src/actuators/alert_cue.c
  src/communication/ble/presence.c
  src/console/commands.c
  src/input/user_button.c
  src/input/fall_alert.c
  src/update/health.c
  src/update/liveness.c
  src/communication/protocol/wire.c
  src/sensors/gnss.c
  src/sensors/fall_detection.c
  src/drivers/lsm6dso_fifo.c
  src/sensors/motion.c
  src/sensors/imu.c
  src/drivers/wio_sx1262.c
  src/communication/lora/link.c
  src/communication/lora/exchange.c
  src/communication/lora/history.c
  src/roster/roster.c
)
target_include_directories(app PRIVATE include)
target_include_directories(app PRIVATE
  ${ZEPHYR_LORAMAC_NODE_MODULE_DIR}/src/radio
  ${ZEPHYR_LORAMAC_NODE_MODULE_DIR}/src/system
  ${ZEPHYR_LORAMAC_NODE_MODULE_DIR}/src/boards
)
