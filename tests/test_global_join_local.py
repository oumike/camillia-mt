# SPDX-License-Identifier: GPL-3.0-or-later
"""Global join messages are local only: src/core/mesh_rx.cpp's globalJoinNote()
adds a line to this device's Global chat and calls nothing that could put a
packet anywhere (LoRa, Global, the configured broker)."""

import re
from pathlib import Path
import unittest

SRC = Path(__file__).resolve().parent.parent / "src" / "core" / "mesh_rx.cpp"

# Every call the body may make. Anything else -- a send, publish, radio or
# queue call -- fails the test and has to be argued for here.
ALLOWED_CALLS = {
    "find", "contains", "joinStep", "add", "remove", "formatJoinLine",
    "get", "addMessage", "sizeof",
}
KEYWORDS = {"if", "return", "while", "for", "switch"}


def join_note_body():
    text = SRC.read_text(encoding="utf-8")
    m = re.search(r"// BEGIN globalJoinNote(.*?)// END globalJoinNote", text, re.S)
    if not m:
        raise AssertionError("globalJoinNote markers not found in mesh_rx.cpp")
    # Drop comments: they may name what the code must not do.
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", m.group(1), flags=re.S)


class GlobalJoinLocalOnly(unittest.TestCase):
    def test_only_allowed_calls(self):
        body = join_note_body()
        body = body.split("{", 1)[1]  # past the signature
        calls = set(re.findall(r"\b([A-Za-z_]\w*)\s*\(", body)) - KEYWORDS
        self.assertTrue(calls, "no calls found; markers misplaced?")
        self.assertEqual(calls - ALLOWED_CALLS, set())

    def test_no_transmit_names(self):
        body = join_note_body()
        for bad in ("send", "publish", "radio", "mqtt", "transmit", "enqueue"):
            self.assertNotIn(bad, body.lower(), bad)

    def test_line_goes_to_global_chat(self):
        self.assertIn("Channels.addMessage(CHAN_GLOBAL", join_note_body())


if __name__ == "__main__":
    unittest.main()
