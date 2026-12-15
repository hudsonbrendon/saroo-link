# Checks on the menu as built (menu/Makefile): it fits where the SAROO loads it, and the SAROO Link's MCU side
# (fw-link), which patches stock ssfirm v0.9 by its addresses, can never take it for v0.9.
import struct, subprocess, sys

elf, bin_ = sys.argv[1:3]
syms = {}
for line in subprocess.run(['docker', 'run', '--rm', '-v', '/:/h', 'saroo-menu-gcc', 'sh-elf-nm', '/h' + __import__('os').path.abspath(elf)],
                           capture_output=True, text=True, check=True).stdout.splitlines():
    p = line.split()
    if len(p) == 3: syms[p[2]] = int(p[0], 16)
data = open(bin_, 'rb').read()
FONT, BSS, MAIL = 0x02020000, 0x02F30000, 0x02F40000
end = syms['__ip_end']
assert end <= FONT - 4, f'the menu ends at {end:#x}, past the font at {FONT:#x}'
assert syms['__bss_start'] == BSS and syms['__bss_end'] <= MAIL, f"the variables and the stack ({syms['__bss_start']:#x}..{syms['__bss_end']:#x}) are not between the agent's blocks and the mailbox"
assert len(data) == 484246, f'ssfirm.bin is {len(data)} bytes; 0x20000 of menu + the font is 484246'
at = lambda a, n: data[a - 0x02000000:a - 0x02000000 + n]
assert struct.unpack('>I', at(0x02006344, 4))[0] not in (0x020073cc, 0x02f00000), 'v0.9 literal look-alike at 0x02006344'
assert at(0x020065d8, 8) != bytes([0x00, 0x02, 0x63, 0x03, 0xcb, 0xf0, 0x40, 0x0e]), "v0.9's CHEAT_patch at 0x020065d8"
rc = syms['_RUN_CHEAT']
w = lambda a: struct.unpack('>H', at(a, 2))[0]
assert w(rc) == 0x4f22 and w(rc + 0x18) & 0xf0ff == 0x400b, 'RUN_CHEAT is not built like v0.9 (the agent counts on its frame)'
print(f'check: ok, {FONT - 4 - end} bytes free before the font, {MAIL - syms["__bss_end"]} after the stack')
