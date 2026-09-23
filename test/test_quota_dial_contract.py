import pathlib
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]


class QuotaDialContractTests(unittest.TestCase):
    def test_glm_client_hits_bigmodel_directly(self):
        client = (ROOT / "main/apps/utilities/glm_client/glm_client.cpp").read_text()
        header = (ROOT / "main/apps/utilities/glm_client/glm_client.h").read_text()

        self.assertIn(
            "https://open.bigmodel.cn/api/monitor/usage/quota/limit", client)
        self.assertIn("crt_bundle_attach", client)
        self.assertIn("CREDIT_LIMIT", client)
        # nextResetTime is epoch-ms beyond int32 range: must parse via valuedouble
        self.assertIn("valuedouble", client)
        self.assertIn("24LL * 3600 * 1000", client)
        self.assertIn("win5h", header)
        self.assertIn("weekly", header)
        self.assertIn("remaining_pct", header)

    def test_deepseek_client_goes_direct_and_keeps_availability_flag(self):
        header = (ROOT / "main/apps/utilities/deepseek_client/deepseek_client.h").read_text()
        client = (ROOT / "main/apps/utilities/deepseek_client/deepseek_client.cpp").read_text()

        self.assertIn("https://api.deepseek.com/user/balance", client)
        self.assertIn("crt_bundle_attach", client)
        self.assertIn("is_available", header)
        self.assertNotIn("orangepi", client)

    def test_config_template_covers_both_keys(self):
        example = (
            ROOT / "main/apps/app_wifi_scan/deepseek_config.example.h").read_text()
        gitignore = (ROOT / ".gitignore").read_text()

        self.assertIn("GLM_API_KEY", example)
        self.assertIn("DEEPSEEK_API_KEY", example)
        self.assertIn("main/apps/app_wifi_scan/deepseek_config.h", gitignore)

    def test_app_switches_pages_via_encoder_and_swipe(self):
        app = (ROOT / "main/apps/app_wifi_scan/app_wifi_scan.cpp").read_text()
        header = (ROOT / "main/apps/app_wifi_scan/app_wifi_scan.h").read_text()

        self.assertIn("SWIPE_DISTANCE", app)
        self.assertIn("wasMoved(true)", app)
        self.assertIn("getDirection()", app)
        # TLS fetches must run pinned to core 1: core 0 has no free
        # interrupt slots for the RSA accelerator once boot drivers are up
        self.assertIn("xTaskCreatePinnedToCore", app)
        self.assertIn("APP_CPU_NUM", app)
        self.assertIn("_run_fetches", app)
        self.assertIn("enum class Page", header)
        self.assertIn("DEEPSEEK = 1", header)
        self.assertIn("Page::GLM", app)
        self.assertIn("GLM_CLIENT::get_quota(GLM_API_KEY)", app)
        self.assertIn("DEEPSEEK_CLIENT::get_balance(DEEPSEEK_API_KEY)", app)
        # Failed page tap retries only that page's source
        self.assertIn("_refetch_current_page", app)

    def test_gui_renders_both_pages_with_indicator(self):
        gui = (ROOT / "main/apps/app_wifi_scan/gui/gui_wifi_scan.cpp").read_text()
        header = (ROOT / "main/apps/app_wifi_scan/gui/gui_wifi_scan.h").read_text()

        self.assertIn("renderGlmPage", header)
        self.assertIn("renderDeepSeekPage", header)
        self.assertIn("_draw_page_dots", gui)
        self.assertIn("_draw_bar", gui)
        self.assertIn("BAR_W = 156", gui)
        self.assertNotIn("5小时窗口", gui)
        self.assertIn("周剩余", gui)
        self.assertIn("账户不可用", gui)
        # Unsynced clock must not produce garbage countdowns
        self.assertIn("EPOCH_2020_MS", gui)


if __name__ == "__main__":
    unittest.main()
