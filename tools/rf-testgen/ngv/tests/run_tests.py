#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
Run every test module and count the individual cases (unittest subTests; a test without subTests
counts as one case).  Writes tests/results.json.

    python tests/run_tests.py [module ...]        e.g. python tests/run_tests.py test_ldpc
"""
import json
import os
import sys
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))

MODULES = ["test_ldpc", "test_constants", "test_sig", "test_tx_structure", "test_mac", "test_dcm", "test_rx", "test_as11p",
           "test_independent", "test_loopback", "test_outputs", "test_rates"]


class CountingResult(unittest.TextTestResult):
    def __init__(self, *a, **k):
        super().__init__(*a, **k)
        self.cases = {}

    def _rec(self, test, ok, sub=False):
        c = self.cases.setdefault(test.id(), {"run": 0, "passed": 0, "failed": 0, "has_sub": False})
        if sub:
            c["has_sub"] = True
        c["run"] += 1
        c["passed" if ok else "failed"] += 1

    def addSubTest(self, test, subtest, err):
        super().addSubTest(test, subtest, err)
        self._rec(test, err is None, sub=True)
        if err is not None:
            c = self.cases[test.id()]
            c.setdefault("failures", []).append(str(subtest._subDescription()))

    def addSuccess(self, test):
        super().addSuccess(test)
        c = self.cases.get(test.id())
        if c is None or not c["has_sub"]:
            self._rec(test, True)

    def addFailure(self, test, err):
        super().addFailure(test, err)
        self._rec(test, False)

    def addError(self, test, err):
        super().addError(test, err)
        self._rec(test, False)


def main():
    mods = sys.argv[1:] or MODULES
    t0 = time.time()
    loader = unittest.TestLoader()
    suite = unittest.TestSuite()
    for m in mods:
        suite.addTests(loader.loadTestsFromName(m))
    runner = unittest.TextTestRunner(verbosity=2, resultclass=CountingResult)
    res = runner.run(suite)
    per_mod = {}
    for tid, c in res.cases.items():
        mod = tid.split(".")[0]
        pm = per_mod.setdefault(mod, {"tests": 0, "cases": 0, "passed": 0, "failed": 0})
        pm["tests"] += 1
        pm["cases"] += c["run"]
        pm["passed"] += c["passed"]
        pm["failed"] += c["failed"]
    total = {"cases": sum(p["cases"] for p in per_mod.values()),
             "passed": sum(p["passed"] for p in per_mod.values()),
             "failed": sum(p["failed"] for p in per_mod.values()),
             "tests": res.testsRun, "errors": len(res.errors), "failures": len(res.failures),
             "seconds": round(time.time() - t0, 1)}
    out = {"modules": per_mod, "total": total, "cases": res.cases}
    path = os.path.join(HERE, "results.json" if not sys.argv[1:] else "results_partial.json")
    with open(path, "w") as f:
        json.dump(out, f, indent=1)
    print("\nPER MODULE:")
    for m, p in per_mod.items():
        print("  %-14s tests %3d  cases %5d  passed %5d  failed %3d" % (m, p["tests"], p["cases"], p["passed"],
                                                                       p["failed"]))
    print("TOTAL: %(tests)d tests, %(cases)d cases, %(passed)d passed, %(failed)d failed, "
          "%(errors)d errors, %(seconds).1f s" % total)
    sys.exit(0 if res.wasSuccessful() else 1)


if __name__ == "__main__":
    main()
