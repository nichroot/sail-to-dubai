#!/usr/bin/env python3
"""Native Sailfish OS NFC Type 2 (NTAG/Ultralight) NDEF writer & eraser.
Uses a single persistent libgio-2.0 GDBus connection so Tag.Acquire() stays
held cleanly across WriteData() and ReadData() verification.
"""
import ctypes
import re
import sys
import time

BUS_DEST = b"org.sailfishos.nfc.daemon"
ADAPTER = b"/nfc0"
G_BUS_TYPE_SYSTEM = 1

URI_PREFIXES = [
    ("https://www.", 0x02),
    ("http://www.", 0x01),
    ("https://", 0x04),
    ("http://", 0x03),
    ("tel:", 0x05),
    ("mailto:", 0x06),
]


def build_text_record(text: str, lang: str = "en") -> bytes:
    lang_b = lang.encode("ascii")[:63]
    text_b = text.encode("utf-8")
    payload = bytes([len(lang_b)]) + lang_b + text_b
    return _wrap_ndef_record(0x01, b"T", payload)


def build_uri_record(uri: str) -> bytes:
    code = 0x00
    body = uri
    for prefix, c in URI_PREFIXES:
        if uri.startswith(prefix):
            code = c
            body = uri[len(prefix):]
            break
    payload = bytes([code]) + body.encode("utf-8")
    return _wrap_ndef_record(0x01, b"U", payload)


def _wrap_ndef_record(tnf: int, rec_type: bytes, payload: bytes) -> bytes:
    flags = 0x80 | 0x40 | (tnf & 0x07)  # MB | ME | TNF
    plen = len(payload)
    if plen < 256:
        flags |= 0x10  # SR
        return bytes([flags, len(rec_type), plen]) + rec_type + payload
    return bytes([flags, len(rec_type)]) + plen.to_bytes(4, "big") + rec_type + payload


def wrap_tlv(ndef_msg: bytes) -> bytes:
    n = len(ndef_msg)
    if n < 0xFF:
        tlv = bytes([0x03, n]) + ndef_msg + b"\xfe"
    else:
        tlv = bytes([0x03, 0xFF]) + n.to_bytes(2, "big") + ndef_msg + b"\xfe"
    pad = (-len(tlv)) % 4
    return tlv + (b"\x00" * pad)


class _GError(ctypes.Structure):
    _fields_ = [
        ("domain", ctypes.c_uint32),
        ("code", ctypes.c_int),
        ("message", ctypes.c_char_p),
    ]


class _GDBus:
    def __init__(self):
        self.glib = ctypes.CDLL("libglib-2.0.so.0")
        self.gio = ctypes.CDLL("libgio-2.0.so.0")

        self.gio.g_bus_get_sync.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.POINTER(ctypes.POINTER(_GError))]
        self.gio.g_bus_get_sync.restype = ctypes.c_void_p

        self.gio.g_dbus_connection_call_sync.argtypes = [
            ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p,
            ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p,
            ctypes.c_void_p, ctypes.c_int, ctypes.c_int,
            ctypes.c_void_p, ctypes.POINTER(ctypes.POINTER(_GError)),
        ]
        self.gio.g_dbus_connection_call_sync.restype = ctypes.c_void_p

        self.glib.g_variant_new_parsed.argtypes = [ctypes.c_char_p]
        self.glib.g_variant_new_parsed.restype = ctypes.c_void_p

        self.glib.g_variant_new_fixed_array.argtypes = [
            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_size_t
        ]
        self.glib.g_variant_new_fixed_array.restype = ctypes.c_void_p

        self.glib.g_variant_new_uint32.argtypes = [ctypes.c_uint32]
        self.glib.g_variant_new_uint32.restype = ctypes.c_void_p

        self.glib.g_variant_new_boolean.argtypes = [ctypes.c_int]
        self.glib.g_variant_new_boolean.restype = ctypes.c_void_p

        self.glib.g_variant_new_tuple.argtypes = [ctypes.POINTER(ctypes.c_void_p), ctypes.c_size_t]
        self.glib.g_variant_new_tuple.restype = ctypes.c_void_p

        self.glib.g_variant_type_new.argtypes = [ctypes.c_char_p]
        self.glib.g_variant_type_new.restype = ctypes.c_void_p

        self.glib.g_variant_type_free.argtypes = [ctypes.c_void_p]

        self.glib.g_variant_get_child_value.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        self.glib.g_variant_get_child_value.restype = ctypes.c_void_p

        self.glib.g_variant_get_uint32.argtypes = [ctypes.c_void_p]
        self.glib.g_variant_get_uint32.restype = ctypes.c_uint32

        self.glib.g_variant_get_fixed_array.argtypes = [
            ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t), ctypes.c_size_t
        ]
        self.glib.g_variant_get_fixed_array.restype = ctypes.c_void_p

        self.glib.g_variant_print.argtypes = [ctypes.c_void_p, ctypes.c_int]
        self.glib.g_variant_print.restype = ctypes.c_void_p

        self.glib.g_variant_unref.argtypes = [ctypes.c_void_p]
        self.glib.g_free.argtypes = [ctypes.c_void_p]
        self.glib.g_error_free.argtypes = [ctypes.POINTER(_GError)]

        err = ctypes.POINTER(_GError)()
        self.conn = self.gio.g_bus_get_sync(G_BUS_TYPE_SYSTEM, None, ctypes.byref(err))
        if not self.conn:
            msg = err.contents.message.decode("utf-8", "replace") if err else "g_bus_get_sync failed"
            if err:
                self.glib.g_error_free(err)
            raise RuntimeError(msg)

    def _tuple(self, variants):
        arr = (ctypes.c_void_p * len(variants))(*variants)
        return self.glib.g_variant_new_tuple(arr, len(variants))

    def _bytes_variant(self, data: bytes):
        vt = self.glib.g_variant_type_new(b"y")
        try:
            buf = ctypes.create_string_buffer(data, len(data))
            # Keep buffer alive inside call via return tuple? Call copies data immediately.
            return self.glib.g_variant_new_fixed_array(vt, buf, len(data), 1)
        finally:
            self.glib.g_variant_type_free(vt)

    def call(self, obj_path: str, iface: str, method: str, params=None, timeout_ms: int = 5000):
        err = ctypes.POINTER(_GError)()
        res = self.gio.g_dbus_connection_call_sync(
            self.conn,
            BUS_DEST,
            obj_path.encode("utf-8"),
            iface.encode("utf-8"),
            method.encode("utf-8"),
            params,
            None,
            0,
            timeout_ms,
            None,
            ctypes.byref(err),
        )
        if not res:
            msg = err.contents.message.decode("utf-8", "replace") if err else f"{iface}.{method} failed"
            if err:
                self.glib.g_error_free(err)
            raise RuntimeError(msg)
        return res

    def print_unref(self, var) -> str:
        ptr = self.glib.g_variant_print(var, 0)
        try:
            return ctypes.cast(ptr, ctypes.c_char_p).value.decode("utf-8", "replace")
        finally:
            self.glib.g_free(ptr)
            self.glib.g_variant_unref(var)

    def get_uint_child_unref(self, var, idx: int = 0) -> int:
        c = self.glib.g_variant_get_child_value(var, idx)
        try:
            return int(self.glib.g_variant_get_uint32(c))
        finally:
            self.glib.g_variant_unref(c)
            self.glib.g_variant_unref(var)

    def get_bytes_child_unref(self, var, idx: int = 0) -> bytes:
        c = self.glib.g_variant_get_child_value(var, idx)
        try:
            n = ctypes.c_size_t(0)
            ptr = self.glib.g_variant_get_fixed_array(c, ctypes.byref(n), 1)
            if not ptr or n.value == 0:
                return b""
            return ctypes.string_at(ptr, n.value)
        finally:
            self.glib.g_variant_unref(c)
            self.glib.g_variant_unref(var)


_BUS = None
_CANCEL = False


def _get_bus() -> _GDBus:
    global _BUS
    if _BUS is None:
        _BUS = _GDBus()
    return _BUS


def cancel():
    global _CANCEL
    _CANCEL = True


def _emit(progress_cb, msg: str):
    if progress_cb:
        progress_cb(msg)
    try:
        import pyotherside
        pyotherside.send("progress", msg)
    except Exception:
        pass


def get_tags():
    bus = _get_bus()
    out = bus.print_unref(bus.call("/nfc0", "org.sailfishos.nfc.Adapter", "GetTags"))
    return re.findall(r"'(/(?:[A-Za-z0-9_]+/?)+)'", out)


def write_tag(mode: str, content: str, timeout: int = 30, progress_cb=None):
    """Wait for a Type 2 tag and atomically write + verify Text, URL, or Erase."""
    global _CANCEL
    _CANCEL = False

    content = (content or "").strip()
    if mode == "text":
        if not content:
            return {"ok": False, "error": "Enter some text first."}
        tlv = wrap_tlv(build_text_record(content))
    elif mode == "url":
        if not content:
            return {"ok": False, "error": "Enter a URL first."}
        if not re.match(r"^[a-zA-Z][a-zA-Z0-9+.-]*:", content):
            content = "https://" + content
        tlv = wrap_tlv(build_uri_record(content))
    elif mode == "erase":
        tlv = wrap_tlv(b"")
    else:
        return {"ok": False, "error": f"Unknown mode: {mode}"}

    try:
        bus = _get_bus()
    except Exception as e:
        return {"ok": False, "error": f"D-Bus error: {e}"}

    _emit(progress_cb, f"Hold NFC tag steady on phone ({len(tlv)} B)...")

    deadline = time.time() + timeout
    last_err = ""
    while time.time() < deadline:
        if _CANCEL:
            return {"ok": False, "error": "Cancelled."}
        try:
            tags = get_tags()
        except Exception as e:
            last_err = str(e)
            time.sleep(0.15)
            continue

        if not tags:
            time.sleep(0.08)
            continue

        tag_path = tags[0]
        acquired = False
        try:
            ifaces = bus.print_unref(bus.call(tag_path, "org.sailfishos.nfc.Tag", "GetInterfaces"))
            if "org.sailfishos.nfc.TagType2" not in ifaces:
                return {"ok": False, "error": f"Not a Type 2 tag ({ifaces})"}

            data_size = bus.get_uint_child_unref(
                bus.call(tag_path, "org.sailfishos.nfc.TagType2", "GetDataSize")
            )
            if len(tlv) > data_size:
                return {"ok": False, "error": f"Too large: {len(tlv)} B > tag capacity {data_size} B"}

            _emit(progress_cb, f"Locking & writing {len(tlv)} B...")

            # Acquire lock on the SAME persistent D-Bus connection!
            p_acq = bus._tuple([bus.glib.g_variant_new_boolean(1)])
            bus.glib.g_variant_unref(bus.call(tag_path, "org.sailfishos.nfc.Tag", "Acquire", p_acq))
            acquired = True

            # Single WriteData call for the full TLV payload
            p_wr = bus._tuple([bus.glib.g_variant_new_uint32(0), bus._bytes_variant(tlv)])
            written = bus.get_uint_child_unref(
                bus.call(tag_path, "org.sailfishos.nfc.TagType2", "WriteData", p_wr)
            )
            if written != len(tlv):
                raise RuntimeError(f"Partial write ({written}/{len(tlv)} B) — hold tag steady")

            # Verify exact bytes read back
            p_rd = bus._tuple([bus.glib.g_variant_new_uint32(0), bus.glib.g_variant_new_uint32(len(tlv))])
            readback = bus.get_bytes_child_unref(
                bus.call(tag_path, "org.sailfishos.nfc.TagType2", "ReadData", p_rd)
            )
            if readback[:len(tlv)] != tlv:
                raise RuntimeError("Verify mismatch — hold tag steady and try again")

            label = "Erased" if mode == "erase" else f"Verified {len(tlv)}/{data_size} B written"
            return {"ok": True, "message": f"{label} OK!"}
        except Exception as e:
            last_err = str(e)
            _emit(progress_cb, f"Retrying ({last_err[:40]}) — hold tag steady...")
            time.sleep(0.25)
        finally:
            if acquired:
                try:
                    bus.glib.g_variant_unref(bus.call(tag_path, "org.sailfishos.nfc.Tag", "Release"))
                except Exception:
                    pass

    return {"ok": False, "error": f"Timed out ({last_err or 'no tag detected'})."}


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("Usage: nfc_writer.py <text|url|erase> [content]")
        sys.exit(1)
    m = sys.argv[1]
    c = " ".join(sys.argv[2:]) if len(sys.argv) > 2 else ""
    res = write_tag(m, c, progress_cb=print)
    print(res.get("message") or res.get("error"))
    sys.exit(0 if res.get("ok") else 1)
