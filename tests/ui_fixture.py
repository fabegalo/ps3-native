"""Own ELF with distinguishable load bytes and a TLS template."""
import struct


def own_image(service_memory=False):
    data = bytearray(0x3000)
    data[:7] = b'\x7fELF\x02\x02\x01'
    struct.pack_into('>HHIQQQIHHHHHH', data, 16, 2, 21, 1, 0x10000, 64, 0, 0, 64, 56, 4, 0, 0, 0)
    rw = 0x6C0000 if service_memory else 0x20000
    for i, header in enumerate(((1, 5, 0x1000, 0x10000, 0x10000, 0x1000, 0x640000 if service_memory else 0x1000, 0x1000),
                                (1, 6, 0x2000, rw, rw, 0x1000, 0x100000 if service_memory else 0x2000, 0x1000),
                                (7, 4, 0x2080, rw+0x80, rw+0x80, 8, 396, 8),
                                (0x60000001,0,0x400,0,0,32,32,4))):
        struct.pack_into('>IIQQQQQQ', data, 64 + 56 * i, *header)
    data[0x1000:0x2000] = bytes(range(256)) * 16
    data[0x2000:0x3000] = bytes(reversed(range(256))) * 16
    struct.pack_into('>8I',data,0x400,32,0x13BCC5F6,1,0x12345678,900,0x90000,0x100000,0)
    if service_memory:
        struct.pack_into('>Q',data,24,rw)
        struct.pack_into('>II',data,0x2000,0x10230,0x6F5558)
        def put(address,words):
            struct.pack_into('>'+'I'*len(words),data,0x1000+address-0x10000,*words)
        def branch(pc,target):return 0x48000001|((target-pc)&0x3FFFFFC)
        put(0x10230,[0x60000000]*19)
        put(0x10230,[0x7C0802A6,0xF8010010,0xF821FF01,branch(0x1023C,0x10338),
                     0xE8010110,0x38210100,0x7C0803A6,0x4E800020])
        put(0x10338,[0x60000000]*117)
        put(0x10338,[0x7C0802A6,0xF8010010,0xF821FF01,branch(0x10344,0x5FBE60),branch(0x10348,0x10200)])
        put(0x104B8,[0x480AAC01,0xE8010110,0x38210100,0x7C0803A6,0x4E800020])
    return bytes(data)
