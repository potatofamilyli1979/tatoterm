"""sign_authenticode.py 的纯命令构造测试（Linux/Windows 都能跑）。"""

import importlib.util
import pathlib
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parents[1] / "sign_authenticode.py"
spec = importlib.util.spec_from_file_location("sign_authenticode", SCRIPT)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class SignCommandTests(unittest.TestCase):
    def test_thumbprint_command(self):
        command = module.build_sign_command(
            "signtool.exe", ["a.exe", "setup.exe"], thumbprint="ABC123"
        )
        self.assertEqual(command[:3], ["signtool.exe", "sign", "/fd"])
        self.assertIn("/sha1", command)
        self.assertIn("ABC123", command)
        self.assertIn("/tr", command)
        self.assertEqual(command[-2:], ["a.exe", "setup.exe"])

    def test_pfx_password_and_redaction(self):
        command = module.build_sign_command(
            "signtool.exe", ["setup.exe"], pfx="cert.pfx", password="secret"
        )
        self.assertIn("/f", command)
        self.assertIn("cert.pfx", command)
        self.assertIn("/p", command)
        self.assertIn("secret", command)
        self.assertNotIn("secret", module.redact(command))
        self.assertIn("***", module.redact(command))

    def test_missing_identity(self):
        with self.assertRaises(ValueError):
            module.build_sign_command("signtool.exe", ["a.exe"])

    def test_missing_files(self):
        with self.assertRaises(ValueError):
            module.build_sign_command("signtool.exe", [], thumbprint="ABC")

    def test_verify_command(self):
        self.assertEqual(
            module.build_verify_command("signtool.exe", ["setup.exe"]),
            ["signtool.exe", "verify", "/pa", "/all", "setup.exe"],
        )

    def test_digest_and_description(self):
        command = module.build_sign_command(
            "signtool.exe", ["a.exe"], thumbprint="ABC", digest="SHA384", description="TatoTerm"
        )
        self.assertEqual(command[3], "SHA384")
        self.assertIn("/d", command)
        self.assertIn("TatoTerm", command)


if __name__ == "__main__":
    unittest.main()
