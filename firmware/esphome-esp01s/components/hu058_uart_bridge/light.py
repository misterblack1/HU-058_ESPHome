import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import light
from esphome.const import CONF_OUTPUT_ID

from . import Hu058UartBridge, hu058_uart_bridge_ns

DEPENDENCIES = ["hu058_uart_bridge"]

Hu058BridgeLight = hu058_uart_bridge_ns.class_("Hu058BridgeLight", light.LightOutput)

CONF_HU058_UART_BRIDGE_ID = "hu058_uart_bridge_id"

CONFIG_SCHEMA = light.RGB_LIGHT_SCHEMA.extend(
    {
        cv.GenerateID(CONF_OUTPUT_ID): cv.declare_id(Hu058BridgeLight),
        cv.GenerateID(CONF_HU058_UART_BRIDGE_ID): cv.use_id(Hu058UartBridge),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_OUTPUT_ID])
    await light.register_light(var, config)

    bridge = await cg.get_variable(config[CONF_HU058_UART_BRIDGE_ID])
    cg.add(var.set_bridge(bridge))
