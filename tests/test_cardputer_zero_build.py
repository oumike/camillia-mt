"""Check Docker Desktop ownership during CardputerZero builds."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class CardputerZeroBuildTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        for directory in ("scripts", "linux", "bin"):
            (self.root / directory).mkdir()
        source = Path(__file__).resolve().parents[1]
        shutil.copyfile(source / "scripts/build-upload-monitor.sh",
                        self.root / "scripts/build-upload-monitor.sh")
        self.command("uname", 'echo Darwin')
        self.command("docker", '''case "$1" in
info) [ -e "$STATE/ready" ] ;;
ps) [ "${OTHER_CONTAINERS:-0}" = 1 ] && echo other; exit 0 ;;
esac''')
        self.command("osascript", '''case "$*" in
*"is running"*) echo "${APP_RUNNING:-false}" ;;
*"to quit"*) echo quit >> "$STATE/events" ;;
esac''')
        self.command("open", 'echo open >> "$STATE/events"; touch "$STATE/ready"')
        self.command("linux/build.sh",
                     'echo build >> "$STATE/events"; exit "${BUILD_STATUS:-0}"',
                     local=True)

    def command(self, name, body, local=False):
        path = self.root / name if local else self.root / "bin" / name
        path.write_text("#!/bin/sh\n" + body + "\n", encoding="utf-8")
        path.chmod(0o755)

    def run_build(self, **variables):
        env = dict(os.environ, PATH=f"{self.root / 'bin'}:{os.environ['PATH']}",
                   STATE=str(self.root), **variables)
        result = subprocess.run(
            ["bash", str(self.root / "scripts/build-upload-monitor.sh"),
             "--cardputer-zero", "--just-build"],
            env=env, text=True, capture_output=True, timeout=15, check=False,
        )
        events = self.root / "events"
        return result, events.read_text().splitlines() if events.exists() else []

    def test_started_docker_closes_after_build(self):
        result, events = self.run_build()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(events, ["open", "build", "quit"])

    def test_started_docker_closes_after_build_failure(self):
        result, events = self.run_build(BUILD_STATUS="7")
        self.assertEqual(result.returncode, 7)
        self.assertEqual(events, ["open", "build", "quit"])

    def test_existing_docker_is_not_closed(self):
        (self.root / "ready").touch()
        result, events = self.run_build()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(events, ["build"])

    def test_other_containers_keep_docker_open(self):
        result, events = self.run_build(OTHER_CONTAINERS="1")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(events, ["open", "build"])
        self.assertIn("Other containers are running", result.stdout)


if __name__ == "__main__":
    unittest.main()
