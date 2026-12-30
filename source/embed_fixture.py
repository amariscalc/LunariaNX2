from pathlib import Path
import sys

data = Path(sys.argv[1]).read_bytes()
print("static const unsigned char expected_elf[] = {")
for offset in range(0, len(data), 16):
    print("    " + ", ".join(f"0x{byte:02x}" for byte in data[offset:offset + 16]) + ",")
print("};")
