"""Verify DXSVC reachability with the actual DCC compiler and linker."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

COMMON = Path(__file__).resolve().parents[1]
DCC = Path(os.environ.get("DCC_DIR", Path.home() / "GitHub" / "dcc"))


class DXSVCStripTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not all((DCC / name).is_file() for name in
                   ("dccmake", "dcc", "dccpeep", "dccrtlstrip",
                    "m80c", "l80c", "DCCRTL.MAC")):
            raise unittest.SkipTest("set DCC_DIR to the DCC toolchain")

    def build(self, directory, name, source):
        (directory / "main.c").write_text(source)
        subprocess.run(
            [str(DCC / "dccmake"), "dcc-input=main.c,DXSVC.C",
             "dcc-output=TEST", f"dcc-build-dir={name}",
             f"dcc-runtime={DCC / 'DCCRTL.MAC'}",
             f"dcc-include-directory={DCC},."],
            cwd=directory, env={**os.environ, "PATH": f"{DCC}{os.pathsep}{os.environ['PATH']}"},
            check=True, capture_output=True, text=True,
        )
        build = directory / name
        return (build / "DXSVC.MAC").read_text(), (build / "TEST.COM").stat().st_size

    def test_unused_functions_and_dependencies(self):
        with tempfile.TemporaryDirectory(prefix="dxsvc-strip-") as temporary:
            directory = Path(temporary)
            for name in ("DXSVC.C", "DXSVC.H"):
                shutil.copy2(COMMON / name, directory / name)
            empty, empty_size = self.build(directory, "empty", "int main(void) { return 0; }\n")
            env, env_size = self.build(
                directory, "env",
                '#include "DXSVC.H"\nstatic char value[256];\n'
                'int main(void) { return svc_env_get("TZ", value, sizeof(value)) < 0; }\n',
            )
            sound, sound_size = self.build(
                directory, "sound",
                '#include "DXSVC.H"\n'
                'int main(void) { return snd_preset(1, SND_COIN) == 0; }\n',
            )
            led, _ = self.build(
                directory, "led",
                '#include "DXSVC.H"\nint main(void) { return led_dec(1); }\n',
            )
            self.assertIn(";@dcc.lto begin _led_dec", led)
            self.assertIn(";@dcc.lto begin LED_SEND_WORD", led)
            for name in ("_led_hex", "_led_text", "_snd_fx", "_dx_getenv"):
                self.assertNotIn(";@dcc.lto begin " + name, led)
            for name in ("_led_dec", "LED_SEND_WORD", "_dx_getenv", "_dx_setenv", "_dx_pollmodels",
                         "_dx_reboot", "_snd_fx", "_svc_begin_request"):
                self.assertNotIn(";@dcc.lto begin " + name, empty)
            self.assertIn(";@dcc.lto begin _dx_getenv", env)
            self.assertIn(";@dcc.lto begin _svc_begin_request", env)
            self.assertNotIn(";@dcc.lto begin _dx_setenv", env)
            self.assertNotIn(";@dcc.lto begin _dx_pollmodels", env)
            self.assertNotIn(";@dcc.lto begin _snd_fx", env)
            self.assertIn(";@dcc.lto begin _snd_fx", sound)
            self.assertNotIn(";@dcc.lto begin _dx_getenv", sound)
            self.assertGreater(env_size, empty_size)
            self.assertGreater(sound_size, empty_size)


if __name__ == "__main__":
    unittest.main()
