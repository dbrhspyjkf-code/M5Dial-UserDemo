import pathlib
import unittest
import urllib.request
import json
import os


ROOT = pathlib.Path(__file__).resolve().parents[1]

# Optional live checks: set QUOTA_LIVE=1 to hit the LAN box directly.
LIVE = os.environ.get("QUOTA_LIVE") == "1"


class QuotaDialContractTests(unittest.TestCase):
    def test_glm_client_prefers_lan_cache_then_falls_back_upstream(self):
        client = (ROOT / "main/apps/utilities/glm_client/glm_client.cpp").read_text()
        header = (ROOT / "main/apps/utilities/glm_client/glm_client.h").read_text()

        # Primary path: LAN cache.
        self.assertIn("%s/glm/quota", client)
        self.assertIn("_parse_cache", client)
        self.assertIn("remaining_pct", client)
        self.assertIn("reset_ms", client)

        # Fallback path: vendor endpoint still reachable with a bearer key,
        # and still the only source of credits + the weekly window.
        self.assertIn(
            "https://open.bigmodel.cn/api/monitor/usage/quota/limit", client)
        self.assertIn("crt_bundle_attach", client)
        self.assertIn("CREDIT_LIMIT", client)
        # nextResetTime is epoch-ms beyond int32 range: must parse via valuedouble
        self.assertIn("valuedouble", client)
        self.assertIn("24LL * 3600 * 1000", client)
        # Buckets are identified by (unit, number) - the untouched 5h entry
        # has no nextResetTime, so the reset-distance heuristic alone would
        # misfile it as the weekly window and hide an exhausted week.
        self.assertIn("_pick_window", client)
        self.assertIn('"unit"', client)
        self.assertIn('"number"', client)
        self.assertIn("u == 3 && n == 5", client)
        self.assertIn("u == 6 && n == 1", client)
        self.assertIn("win5h", header)
        self.assertIn("weekly", header)
        self.assertIn("remaining_pct", header)

    def test_deepseek_client_reads_lan_service_only(self):
        header = (ROOT / "main/apps/utilities/deepseek_client/deepseek_client.h").read_text()
        client = (ROOT / "main/apps/utilities/deepseek_client/deepseek_client.cpp").read_text()

        self.assertIn("%s/api/deepseek/balance", client)
        # No vendor call and no on-device key any more.
        self.assertNotIn("api.deepseek.com", client)
        self.assertNotIn("Authorization", client)
        self.assertNotIn("crt_bundle_attach", client)
        # Availability flag stays in the payload so arrears can be shown.
        self.assertIn("is_available", header)
        self.assertIn("is_available", client)

    def test_config_template_covers_lan_base_url_and_keys(self):
        example = (
            ROOT / "main/apps/app_wifi_scan/deepseek_config.example.h").read_text()
        gitignore = (ROOT / ".gitignore").read_text()

        self.assertIn("QUOTA_API_BASE_URL", example)
        self.assertIn("GLM_API_KEY", example)
        self.assertIn("DEEPSEEK_API_KEY", example)
        self.assertIn("main/apps/app_wifi_scan/deepseek_config.h", gitignore)

    def test_app_switches_pages_via_encoder_and_swipe(self):
        app = (ROOT / "main/apps/app_wifi_scan/app_wifi_scan.cpp").read_text()
        header = (ROOT / "main/apps/app_wifi_scan/app_wifi_scan.h").read_text()

        self.assertIn("SWIPE_DISTANCE", app)
        self.assertIn("wasMoved(true)", app)
        self.assertIn("getDirection()", app)
        # Fetches must run pinned to core 1: core 0 has no free
        # interrupt slots for the RSA accelerator once boot drivers are up.
        # The GLM fallback still does TLS, so this stays required.
        self.assertIn("xTaskCreatePinnedToCore", app)
        self.assertIn("APP_CPU_NUM", app)
        self.assertIn("_run_fetches", app)
        self.assertIn("enum class Page", header)
        self.assertIn("DEEPSEEK = 1", header)
        self.assertIn("Page::GLM", app)
        self.assertIn("GLM_CLIENT::get_quota(QUOTA_API_BASE_URL, GLM_API_KEY)", app)
        self.assertIn("DEEPSEEK_CLIENT::get_balance(QUOTA_API_BASE_URL)", app)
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
        # Cached payload has no credits: hide the line instead of "0 / 0"
        self.assertIn("primary->total > 0", gui)
        # Exhausted weekly bucket must be stated, not shown as "周剩余 0%"
        self.assertIn("周额度已用完", gui)
        # Unsynced clock must not produce garbage countdowns
        self.assertIn("EPOCH_2020_MS", gui)


@unittest.skipUnless(LIVE, "set QUOTA_LIVE=1 to hit the LAN quota service")
class LanQuotaLiveTests(unittest.TestCase):
    BASE = "http://192.168.1.200:8766"

    def _get(self, path):
        with urllib.request.urlopen(self.BASE + path, timeout=8) as resp:
            return json.loads(resp.read().decode())

    def test_deepseek_balance_endpoint(self):
        data = self._get("/api/deepseek/balance")
        self.assertTrue(data.get("ok"))
        for field in ("currency", "total_balance",
                      "granted_balance", "topped_up_balance"):
            self.assertIn(field, data)

    def test_glm_quota_endpoint_shape(self):
        data = self._get("/glm/quota")
        # ok may be false while the box has no cache; shape must still parse
        self.assertIn("ok", data)
        if data.get("ok"):
            self.assertIn("remaining_pct", data)


if __name__ == "__main__":
    unittest.main()
