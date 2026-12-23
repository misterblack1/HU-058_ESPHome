import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor, sensor, time as time_, uart
from esphome.const import CONF_ID, PLATFORM_ESP32, PLATFORM_ESP8266

CODEOWNERS = ["@misterblack1"]
DEPENDENCIES = ["uart"]
ESP_PLATFORMS = [PLATFORM_ESP8266, PLATFORM_ESP32]

hu058_uart_bridge_ns = cg.esphome_ns.namespace("hu058_uart_bridge")
Hu058UartBridge = hu058_uart_bridge_ns.class_(
    "Hu058UartBridge", cg.Component, uart.UARTDevice
)

CONF_TIME_ID = "time_id"
CONF_BUTTON1_ID = "button1_id"
CONF_BUTTON2_ID = "button2_id"
CONF_TEMPERATURE_ID = "temperature_id"
CONF_LIGHT_LEVEL_ID = "light_level_id"
CONF_MAX_CURRENT = "max_current"
CONF_TWELVE_HOUR = "twelve_hour"
CONF_BLINK_COLON = "blink_colon"
CONF_NTC_BETA = "ntc_beta"
CONF_NTC_R0 = "ntc_r0"
CONF_ALARM_TIMEOUT_MS = "alarm_timeout_ms"

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Hu058UartBridge),
            cv.Optional(CONF_TIME_ID): cv.use_id(time_.RealTimeClock),
            cv.Optional(CONF_BUTTON1_ID): cv.use_id(binary_sensor.BinarySensor),
            cv.Optional(CONF_BUTTON2_ID): cv.use_id(binary_sensor.BinarySensor),
            cv.Optional(CONF_TEMPERATURE_ID): cv.use_id(sensor.Sensor),
            cv.Optional(CONF_LIGHT_LEVEL_ID): cv.use_id(sensor.Sensor),
            cv.Optional(CONF_MAX_CURRENT, default=15): cv.int_range(min=0, max=15),
            cv.Optional(CONF_TWELVE_HOUR, default=True): cv.boolean,
            cv.Optional(CONF_BLINK_COLON, default=True): cv.boolean,
            cv.Optional(CONF_NTC_BETA, default=3950.0): cv.float_range(min=1.0),
            cv.Optional(CONF_NTC_R0, default=10000.0): cv.float_range(min=1.0),
            cv.Optional(CONF_ALARM_TIMEOUT_MS, default=300000): cv.int_range(
                min=1000, max=3600000
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(uart.UART_DEVICE_SCHEMA)
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)

    if CONF_TIME_ID in config:
        rtc = await cg.get_variable(config[CONF_TIME_ID])
        cg.add(var.set_time(rtc))

    if CONF_BUTTON1_ID in config:
        btn1 = await cg.get_variable(config[CONF_BUTTON1_ID])
        cg.add(var.register_button1(btn1))

    if CONF_BUTTON2_ID in config:
        btn2 = await cg.get_variable(config[CONF_BUTTON2_ID])
        cg.add(var.register_button2(btn2))

    if CONF_TEMPERATURE_ID in config:
        temp = await cg.get_variable(config[CONF_TEMPERATURE_ID])
        cg.add(var.register_temperature_sensor(temp))

    if CONF_LIGHT_LEVEL_ID in config:
        ldr = await cg.get_variable(config[CONF_LIGHT_LEVEL_ID])
        cg.add(var.register_light_sensor(ldr))

    cg.add(var.set_max_current(config[CONF_MAX_CURRENT]))
    cg.add(var.set_twelve_hour(config[CONF_TWELVE_HOUR]))
    cg.add(var.set_blink_colon(config[CONF_BLINK_COLON]))
    cg.add(var.set_ntc_beta(config[CONF_NTC_BETA]))
    cg.add(var.set_ntc_r0(config[CONF_NTC_R0]))
    cg.add(var.set_alarm_timeout_ms(config[CONF_ALARM_TIMEOUT_MS]))
