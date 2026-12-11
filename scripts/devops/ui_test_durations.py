"""Prints the time of every test of the Run Tests steps: a table for pytest's, a table for the C++ UI tests.

Reads the JUnit xml of pytest (--junitxml) and the xml of SmileInspectorUiTests.exe (--gtest_output=xml:...),
whichever of them exists. Prints the tables to the console and, on GitHub Actions, adds them to the job summary.

The two are not there to be compared: the UI scenarios are all C++ now, and what pytest still runs (test_batch,
test_ui_links) starts an executable of its own per test. The tables show where the time of the job goes:
- a pytest test starts an application of its own, so its time holds that start (setup + call + teardown);
- the C++ tests share one application, started before the first of them; its startup time is a row of its own.

Usage: py -3.12 scripts/devops/ui_test_durations.py --pytest pytest-results.xml --gtest ui-tests.xml
"""

import argparse
import os
import sys
import xml.etree.ElementTree as ET


def outcome(testcase):
    for tag, name in (("failure", "failed"), ("error", "error"), ("skipped", "skipped")):
        if testcase.find(tag) is not None:
            return name
    if testcase.get("result") == "skipped":  # gtest marks a disabled test this way
        return "skipped"
    return "passed"


def read_cases(path):
    """(name, outcome, seconds) of every test case in a JUnit-style xml."""
    root = ET.parse(path).getroot()
    rows = []
    for testcase in root.iter("testcase"):
        name = f'{testcase.get("classname", "")}.{testcase.get("name", "")}'.lstrip(".")
        rows.append((name, outcome(testcase), float(testcase.get("time", 0))))
    return root, rows


def table(title, rows, note):
    lines = [f"### {title}", "", note, "", "| test | result | seconds |", "|---|---|---:|"]
    lines += [f"| {name} | {result} | {seconds:.1f} |" for name, result, seconds in rows]
    total = sum(seconds for _, _, seconds in rows)
    lines += [f"| **total, {len(rows)} tests** | | **{total:.1f}** |", ""]
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--pytest", help="JUnit xml written by pytest --junitxml")
    parser.add_argument("--gtest", help="xml written by SmileInspectorUiTests.exe --gtest_output=xml:...")
    args = parser.parse_args()

    lines = ["## Test durations", ""]
    found = False

    if args.pytest and os.path.isfile(args.pytest):
        found = True
        _, rows = read_cases(args.pytest)
        rows.sort(key=lambda row: -row[2])
        lines += table("Python (pytest)", rows, "Each test starts its own application; its time includes that start.")
    elif args.pytest:
        lines += [f"Python: no report at `{args.pytest}`.", ""]

    if args.gtest and os.path.isfile(args.gtest):
        found = True
        root, rows = read_cases(args.gtest)
        rows.sort(key=lambda row: -row[2])
        startup = next((p.get("value") for p in root.findall("./properties/property")
                        if p.get("name") == "app_startup_seconds"), None)
        note = "The tests share one application, started once before them; the times below leave that start out."
        lines += table("C++ (SmileInspectorUiTests)", rows, note)
        if startup is not None:
            whole = float(startup) + float(root.get("time", 0))
            lines += [f"Application startup: **{float(startup):.1f} s**; startup plus all the tests: **{whole:.1f} s**.", ""]
    elif args.gtest:
        lines += [f"C++: no report at `{args.gtest}`.", ""]

    text = "\n".join(lines)
    print(text)
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8") as f:
            f.write(text + "\n")
    if not found:
        print("No test report found.")
    return 0  # a report, not a gate: the test steps themselves fail the job


if __name__ == "__main__":
    sys.exit(main())
