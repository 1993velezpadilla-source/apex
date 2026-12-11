import importlib.util
from pathlib import Path
import unittest

path = Path(__file__).resolve().parents[1] / "configure_gradle_repositories.py"
spec = importlib.util.spec_from_file_location("gradle_repositories", path)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class GradleRepositoriesTests(unittest.TestCase):
    def test_generated_buildscript_and_allprojects(self):
        source = ('buildscript {\n repositories {\n  google()\n  mavenCentral()\n }\n'
                  " dependencies { classpath 'com.android.tools.build:gradle:8.10.0' }\n}\n"
                  'allprojects {\n repositories {\n  google()\n  mavenCentral()\n }\n}\n')
        patched = module.add_central_mirror(source)
        self.assertEqual(patched.count(module.MIRROR), 2)
        self.assertEqual(patched.count('mavenCentral()'), 2)
        self.assertEqual(patched.count('google()'), 2)
        self.assertIn("classpath 'com.android.tools.build:gradle:8.10.0'", patched)
        self.assertEqual(module.add_central_mirror(patched), patched)
        self.assertEqual(patched.replace('  maven { url "' + module.MIRROR + '" }\n', ''), source)

    def test_unexpected_generated_source_is_rejected(self):
        with self.assertRaises(ValueError):
            module.add_central_mirror('repositories { google() }')


if __name__ == "__main__":
    unittest.main()
