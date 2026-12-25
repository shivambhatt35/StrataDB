#!/usr/bin/env python3
"""End-to-end process tests for invalid flags, physical plans, and CSV."""
import json
from pathlib import Path
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = (Path(sys.argv.pop(1)) if len(sys.argv) > 1 else ROOT / "build/stratadb").resolve()


class CliTests(unittest.TestCase):
    def invoke(self, *args):
        return subprocess.run([str(BINARY), *args], cwd=ROOT, text=True, capture_output=True)

    def test_explain_no_io(self):
        p = self.invoke("--query", "join", "--fact-csv", "missing.csv", "--explain")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn("HashInnerJoin", p.stdout)
        self.assertIn("BatchScan", p.stdout)

    def test_invalid_flags(self):
        for args in [("--rows", "-1"), ("--repeats", "3oops"), ("--batch", "0"),
                     ("--query", "bad"), ("--threshold", "100bad"), ("--rows",)]:
            with self.subTest(args=args):
                p = self.invoke(*args)
                self.assertNotEqual(p.returncode, 0)
                self.assertIn("StrataDB:", p.stderr)

    def test_csv_fixture(self):
        p = self.invoke("--query", "join", "--fact-csv", "examples/transactions.csv",
                        "--dim-csv", "examples/customers.csv", "--threshold", "100",
                        "--batch", "2", "--repeats", "1")
        self.assertEqual(p.returncode, 0, p.stderr)
        result = json.loads(p.stdout)
        self.assertEqual(result["result"], [[10, 800, 2], [11, 300, 1], [20, 250, 1]])
        self.assertEqual(result["rows"], 6)
        self.assertEqual(len(result["times_ms"]), 1)

    def test_empty_input(self):
        p = self.invoke("--query", "scan", "--rows", "0", "--repeats", "1")
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(json.loads(p.stdout)["result"], [0, 0])


if __name__ == "__main__":
    unittest.main()
