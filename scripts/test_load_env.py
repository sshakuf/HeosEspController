import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from load_env import parse_env, render_header  # noqa: E402


class LoadEnvTest(unittest.TestCase):
    def test_plain(self):
        self.assertEqual(parse_env("WIFI_SSID=home\n")["WIFI_SSID"], "home")

    def test_quotes(self):
        self.assertEqual(parse_env('WIFI_PASSWORD="a b#c"\n')["WIFI_PASSWORD"], "a b#c")

    def test_unquoted_hash(self):
        self.assertEqual(parse_env("WIFI_PASSWORD=ab#cd\n")["WIFI_PASSWORD"], "ab#cd")

    def test_comment_blank(self):
        self.assertEqual(parse_env("# x\n\nA=1\n"), {"A": "1"})

    def test_special_characters_survive_end_to_end(self):
        h = render_header(parse_env('WIFI_SSID=My Net\nWIFI_PASSWORD=p"a\\s$ #w\n'))
        self.assertIn(r'#define WIFI_PASSWORD "p\"a\\s$ #w"', h)
        self.assertIn('#define WIFI_SSID "My Net"', h)

    def test_bom_is_ignored(self):
        self.assertEqual(parse_env("\ufeffWIFI_SSID=home\n")["WIFI_SSID"], "home")

    def test_escape(self):
        h = render_header({"WIFI_SSID": "s", "WIFI_PASSWORD": 'p"\\$ x'})
        self.assertIn(r'#define WIFI_PASSWORD "p\"\\$ x"', h)

    def test_defaults(self):
        h = render_header({"WIFI_SSID": "s", "WIFI_PASSWORD": "p"})
        self.assertIn("#define VOLUME_CAP 60", h)
        self.assertIn('#define ZONE2_NAME "Zone 2"', h)

    def test_spotify_settings_are_optional(self):
        h = render_header({"WIFI_SSID": "s", "WIFI_PASSWORD": "p"})
        self.assertIn('#define SPOTIFY_CLIENT_ID ""', h)
        self.assertIn('#define SPOTIFY_REFRESH_TOKEN ""', h)
        self.assertIn('#define SPOTIFY_DEVICE_NAME ""', h)

    def test_spotify_settings_pass_through(self):
        h = render_header({"WIFI_SSID": "s", "WIFI_PASSWORD": "p", "SPOTIFY_CLIENT_ID": "abc",
                           "SPOTIFY_CLIENT_SECRET": "def", "SPOTIFY_REFRESH_TOKEN": "AQ-x_y"})
        self.assertIn('#define SPOTIFY_CLIENT_ID "abc"', h)
        self.assertIn('#define SPOTIFY_CLIENT_SECRET "def"', h)
        self.assertIn('#define SPOTIFY_REFRESH_TOKEN "AQ-x_y"', h)

    def test_ota_password_is_optional(self):
        self.assertIn('#define OTA_PASSWORD ""', render_header({"WIFI_SSID": "s", "WIFI_PASSWORD": "p"}))
        h = render_header({"WIFI_SSID": "s", "WIFI_PASSWORD": "p", "OTA_PASSWORD": "abc123"})
        self.assertIn('#define OTA_PASSWORD "abc123"', h)

    def test_missing_required(self):
        with self.assertRaises(SystemExit):
            render_header({"WIFI_SSID": "s"})

    def test_cap_range(self):
        with self.assertRaises(SystemExit):
            render_header({"WIFI_SSID": "s", "WIFI_PASSWORD": "p", "VOLUME_CAP": "120"})


if __name__ == "__main__":
    unittest.main()
