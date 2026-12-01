"""Bind audited trophy verification parameters to the original local firmware."""
import hashlib
from pathlib import Path
import struct
import sys


def audited_image(source):
    with Path(source).open('rb') as stream:
        data = stream.read(1024 * 1024 + 1)
    if len(data)>1024 * 1024:
        raise ValueError('Trophy service reference exceeds the input limit')
    # Retail 4.93 np_trophy_util; offsets describe data, never substitute guest code.
    if hashlib.sha256(data).hexdigest() != '7eef5982026ac3d40dacc11473663a8da7e61c0f3efd4e733163928c5d8b3c22':
        raise ValueError('Trophy service reference revision has not been audited')
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'external/ps3recomp/tools'))
    from lift_prx import Prx
    original = Prx(Path(source))
    if original.data != data:
        raise ValueError('Original trophy service changed while reading')
    return original.build_image(0)[0]


def reference(source):
    image = audited_image(source)
    version = struct.unpack_from('>I', image, 0x55C58)[0]
    # The SDK stores the modulus in least-significant-first 64-bit limbs.
    modulus = b''.join(image[0x55C60+i*8:0x55C68+i*8] for i in reversed(range(16)))
    return version, modulus, bytes(image[0x55D60:0x55DA0])


def generate(source, output):
    version, modulus, key = reference(source)
    def array(name, value):
        return 'static const uint8_t '+name+'[]={'+','.join(str(b) for b in value)+'};\n'
    text = '#include "native_trophy.h"\nnamespace {\n'+array('modulus',modulus)+array('key',key)
    text += 'struct Reference { Reference() { ps3_native_trophy_reference('+str(version)+',modulus,key); } }; Reference reference; }\n'
    output = Path(output)
    if not output.is_file() or output.read_text(encoding='utf-8') != text:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(text, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    generate(sys.argv[1], sys.argv[2])
