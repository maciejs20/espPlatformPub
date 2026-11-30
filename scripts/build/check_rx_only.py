# Receive-only rule of the passive TF-Bus receiver (src/diag/tfbus_rx/, docs/contract.md section 20): no code line of
# that directory, in either firmware tree of a product (src/, platform/src/), may write to a UART, drive RTS, switch the
# UART mode (RS-485 half duplex drives the line), route a TX pin (uart_set_pin with a TX argument other than
# UART_PIN_NO_CHANGE) or install a driver with a TX ring.  Read by check_targets.py; Python standard library only.
#
#   errors(root, include_roots) -> list of "file:line: text" errors
#
# Does not check: code outside that directory (a product checks its own UART users), calls through function pointers.

import glob
import os
import re

# The receiver's directory below a firmware tree.
RX_DIR = "diag/tfbus_rx/"
# Calls that transmit or drive the line.
_WRITE_RE = re.compile(r"\b(uart_write_bytes|uart_write_bytes_with_break|uart_tx_chars|uart_set_rts|uart_set_mode"
                       r"|uart_set_line_inverse|uart_wait_tx_done)\s*\(")
# uart_set_pin(port, tx, ...): the TX argument.
_SET_PIN_RE = re.compile(r"\buart_set_pin\s*\(\s*[^,]+,\s*([^,]+?)\s*,")
# uart_driver_install(port, rx, tx, ...): the TX ring size.
_INSTALL_RE = re.compile(r"\buart_driver_install\s*\(\s*[^,]+,\s*[^,]+,\s*([^,]+?)\s*,")
_SOURCE_EXT = (".h", ".hpp", ".cpp", ".c", ".inc")


def code_of(text):
    """`text` without // and /* */ comments, line numbers kept."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def file_errors(rel, text):
    """Errors of one source file `rel` with content `text`."""
    errors = []
    code = code_of(text)
    for number, line in enumerate(code.split("\n"), 1):
        m = _WRITE_RE.search(line)
        if m:
            errors.append("%s:%d: %s in the receive-only receiver" % (rel, number, m.group(1)))
    flat = re.sub(r"\s+", " ", code)
    for m in _SET_PIN_RE.finditer(flat):
        if m.group(1) != "UART_PIN_NO_CHANGE":
            errors.append("%s: uart_set_pin routes a TX pin (%s) in the receive-only receiver" % (rel, m.group(1)))
    for m in _INSTALL_RE.finditer(flat):
        if m.group(1) != "0":
            errors.append("%s: uart_driver_install with a TX ring (%s) in the receive-only receiver"
                          % (rel, m.group(1)))
    return errors


def errors(root, include_roots):
    """Errors of every source file of the receiver's directory below the firmware trees `include_roots` of `root`."""
    found = []
    for top in include_roots:
        base = os.path.join(root, top, RX_DIR)
        for path in sorted(glob.glob(os.path.join(base, "**", "*"), recursive=True)):
            if not path.endswith(_SOURCE_EXT):
                continue
            rel = os.path.relpath(path, root).replace(os.sep, "/")
            with open(path, encoding="utf-8", errors="replace") as f:
                found += file_errors(rel, f.read())
    return found
