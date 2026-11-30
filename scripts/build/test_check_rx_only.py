#!/usr/bin/env python3
# Tests of check_rx_only.py (the receive-only rule of src/diag/tfbus_rx/) on small trees in a temp directory, and of
# the real tree.
# Run: python3 scripts/build/test_check_rx_only.py

import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_rx_only  # noqa: E402

_GOOD = ("uart_driver_install(port_, spec.rx_ring_bytes, 0, spec.events, &events_, 0);\n"
         "uart_set_pin(port_, UART_PIN_NO_CHANGE, pins.rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);\n"
         "// uart_write_bytes(port_, b, 1) is never called\n")


class RxOnlyTest(unittest.TestCase):
    """One requirement per test; both firmware trees of a product."""

    def run_on(self, files):
        """Writes `files` (path: text) into a temporary tree and returns the errors."""
        with tempfile.TemporaryDirectory() as root:
            for rel, text in files.items():
                path = os.path.join(root, rel)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "w", encoding="utf-8") as f:
                    f.write(text)
            return check_rx_only.errors(root, ("src", "platform/src"))

    def test_receive_only_code_passes(self):
        self.assertEqual(self.run_on({"platform/src/diag/tfbus_rx/rx.cpp": _GOOD}), [])

    def test_write_call_refused(self):
        self.assertEqual(self.run_on({"platform/src/diag/tfbus_rx/rx.cpp": _GOOD + "uart_write_bytes(p, b, 1);\n"}),
                         ["platform/src/diag/tfbus_rx/rx.cpp:4: uart_write_bytes in the receive-only receiver"])

    def test_every_line_call_refused(self):
        calls = ["uart_write_bytes_with_break(p, b, 1, 2);", "uart_tx_chars(p, b, 1);", "uart_set_rts(p, 1);",
                 "uart_set_mode(p, UART_MODE_RS485_HALF_DUPLEX);", "uart_set_line_inverse(p, 1);",
                 "uart_wait_tx_done(p, 1);"]
        got = self.run_on({"src/diag/tfbus_rx/x.cpp": "\n".join(calls) + "\n"})
        self.assertEqual(len(got), len(calls))

    def test_tx_pin_refused(self):
        text = "uart_set_pin(port_,\n  17, pins.rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);\n"
        self.assertEqual(self.run_on({"src/diag/tfbus_rx/x.cpp": text}),
                         ["src/diag/tfbus_rx/x.cpp: uart_set_pin routes a TX pin (17) in the receive-only receiver"])

    def test_tx_ring_refused(self):
        text = "uart_driver_install(port_, 4096, 256, 32, &q, 0);\n"
        self.assertEqual(self.run_on({"src/diag/tfbus_rx/x.cpp": text}),
                         ["src/diag/tfbus_rx/x.cpp: uart_driver_install with a TX ring (256) in the receive-only "
                          "receiver"])

    def test_other_directories_not_checked(self):
        self.assertEqual(self.run_on({"src/tfbus/uart.cpp": "uart_write_bytes(p, b, 1);\n"}), [])

    def test_real_tree_passes(self):
        root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
        self.assertEqual(check_rx_only.errors(root, ("src",)), [])
        self.assertTrue(os.path.isfile(os.path.join(root, "src", check_rx_only.RX_DIR, "tfbus_rx.cpp")))


if __name__ == "__main__":
    unittest.main()
