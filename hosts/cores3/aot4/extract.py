"""Extract only the verified, side-effect-free three-electrode arithmetic."""
import hashlib
from pathlib import Path
import re
import sys

source = Path(sys.argv[1]).read_bytes()
digest = hashlib.sha256(source).hexdigest()
if digest != '9d62d882c9b4ad2ae18454d1a2fa79c2bfae7d32519dcc3c8cdb51a88a6f2077':
    raise ValueError('unreviewed Si12T revision')
driver = source.decode()
if 'const REG_OUTPUT1 = 0x10' not in driver:
    raise ValueError('unexpected Si12T register')
match = re.search(r'if \(channels === 3\) \{\s+const bits = this\.#io\.readUint8\(REG_OUTPUT1\) & (0x[\da-f]+)\s+'
                  r'if \(bits !== this\.#headBits\) \{\s+this\.#headSample = Object\.freeze\(\[([a-z0-9 >&,()]+)\]\)', driver)
if not match:
    raise ValueError('unexpected sample() shape')
mask, expressions = match.groups()
if len(expressions.split(',')) != 3:
    raise ValueError('unexpected channel count')
print(f'''// Generated from Stack-chan Si12T.sample(), source SHA-256 {digest}
typedef struct {{ unsigned ch0, ch1, ch2; }} si12t_sample;
static si12t_sample decode_si12t(unsigned value) {{
    const unsigned bits = value & {mask};
    return (si12t_sample){{{expressions}}};
}}''')
