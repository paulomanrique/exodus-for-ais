#ifndef __PLATFORMKEYCODES_H__
#define __PLATFORMKEYCODES_H__

// System::TranslateKeyCode maps a "platform key code" onto Exodus's own KeyCode enum. On
// Windows those platform codes are Win32 virtual-key codes, supplied by the message loop.
//
// A headless build has no window system, so it has no native key code space of its own -
// input arrives by name over the control interface and is resolved through GetKeyCodeID.
// Rather than invent a second numbering and a second mapping table, we adopt the Win32
// virtual-key numbering as the platform-neutral key code space, and both builds share one
// table.
//
// That choice is deliberate and matters beyond convenience: the cycle-equivalence gate
// compares a Linux run against a Windows run of the same input sequence. Sharing a single
// key code space removes an entire class of difference between the two sides, so a
// divergence in the trace means an emulation difference rather than a translation one.
//
// Values are the documented Win32 constants and must not be renumbered.
#ifndef _WIN32

#define VK_BACK      0x08
#define VK_TAB       0x09
#define VK_RETURN    0x0D
#define VK_PAUSE     0x13
#define VK_CAPITAL   0x14
#define VK_ESCAPE    0x1B
#define VK_SPACE     0x20
#define VK_PRIOR     0x21
#define VK_NEXT      0x22
#define VK_END       0x23
#define VK_HOME      0x24
#define VK_LEFT      0x25
#define VK_UP        0x26
#define VK_RIGHT     0x27
#define VK_DOWN      0x28
#define VK_SNAPSHOT  0x2C
#define VK_INSERT    0x2D
#define VK_DELETE    0x2E
#define VK_NUMLOCK   0x90
#define VK_SCROLL    0x91

#define VK_SHIFT     0x10
#define VK_CONTROL   0x11
#define VK_MENU      0x12   // Alt
#define VK_LWIN      0x5B
#define VK_RWIN      0x5C
#define VK_APPS      0x5D   // Context menu key

#define VK_F1        0x70
#define VK_F2        0x71
#define VK_F3        0x72
#define VK_F4        0x73
#define VK_F5        0x74
#define VK_F6        0x75
#define VK_F7        0x76
#define VK_F8        0x77
#define VK_F9        0x78
#define VK_F10       0x79
#define VK_F11       0x7A
#define VK_F12       0x7B

#endif // !_WIN32
#endif
