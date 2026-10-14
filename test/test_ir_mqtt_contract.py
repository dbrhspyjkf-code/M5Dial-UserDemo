import pathlib
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]


class IrMqttContractTests(unittest.TestCase):
    def test_secret_safe_mqtt_config_contract(self):
        example_path = ROOT / "main/apps/utilities/ir_bridge/ir_bridge_config.example.h"
        self.assertTrue(example_path.exists())
        example = example_path.read_text()
        gitignore = (ROOT / ".gitignore").read_text()

        self.assertIn("ir_bridge_config.h", gitignore)
        self.assertIn("IR_MQTT_BROKER_URI", example)
        self.assertIn("IR_MQTT_USERNAME", example)
        self.assertIn("IR_MQTT_PASSWORD", example)

    def test_rmt_service_uses_port_b_and_nvs(self):
        service = (ROOT / "main/apps/utilities/ir_service/ir_service.cpp").read_text()

        self.assertIn("IR_TX_GPIO = 2", service)
        self.assertIn("IR_RX_GPIO = 1", service)
        self.assertIn("rmt_apply_carrier", service)
        self.assertIn("frequency_hz = 38000", service)
        self.assertIn("rmt_new_rx_channel", service)
        self.assertIn("nvs_set_blob", service)
        self.assertIn("nvs_get_blob", service)

    def test_mqtt_bridge_contract(self):
        bridge = (ROOT / "main/apps/utilities/ir_bridge/ir_bridge.cpp").read_text()
        cmake = (ROOT / "main/CMakeLists.txt").read_text()
        main = (ROOT / "main/main.cpp").read_text()

        self.assertIn("esp_mqtt_client_init", bridge)
        self.assertIn('"m5dial/ir/command"', bridge)
        self.assertIn('"m5dial/ir/status"', bridge)
        self.assertIn('"m5dial/ir/learned"', bridge)
        self.assertIn("IR_MQTT_DISCOVERY_PREFIX", bridge)
        self.assertIn("/button/m5dial_ir_", bridge)
        self.assertIn('"action"', bridge)
        self.assertIn('"slot"', bridge)
        for component in ("mqtt", "driver", "nvs_flash"):
            self.assertIn(component, cmake)
        self.assertIn("IR_BRIDGE::init()", main)


if __name__ == "__main__":
    unittest.main()
