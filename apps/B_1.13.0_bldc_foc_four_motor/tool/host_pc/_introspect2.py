import pysoem, inspect, struct
m = pysoem.Master()
m.open(r"\Device\NPF_{A202DFCB-D13A-49D2-9A1C-E2816E8EC11F}")
m.config_init()
sl = m.slaves[0]
print("=== pysoem config_dc / dc_sync signatures ===")
try:
    print("config_dc:", inspect.signature(m.config_dc))
except Exception as e:
    print("config_dc sig err:", e)
try:
    print("dc_sync:", inspect.signature(sl.dc_sync))
except Exception as e:
    print("dc_sync sig err:", e)
print("config_dc doc:", (m.config_dc.__doc__ or "")[:400])
print("dc_sync doc:", (sl.dc_sync.__doc__ or "")[:400])

def sdo_u16(idx, sub):
    try:
        r = sl.sdo_read(idx, sub)
        return struct.unpack("<H", r[:2])[0] if isinstance(r, bytes) else int(r)
    except Exception as e:
        return "ERR:%s" % e
def sdo_u32(idx, sub):
    try:
        r = sl.sdo_read(idx, sub)
        return struct.unpack("<I", r[:4])[0] if isinstance(r, bytes) else int(r)
    except Exception as e:
        return "ERR:%s" % e

print("\n=== 0x1C32 (out SM sync) ===")
for s in (1,2,3,4,5,6,11):
    print("  [%d] = %s" % (s, sdo_u16(0x1C32, s)))
print("=== 0x1C33 (in SM sync) ===")
for s in (1,2,3,4,5,6,11):
    print("  [%d] = %s" % (s, sdo_u16(0x1C33, s)))
print("\n=== try: write CycleTimeSync0(0x1C32:2)=10ms then config_dc ===")
try:
    sl.sdo_write(0x1C32, 2, struct.pack("<I", 10_000_000))
    print("  wrote 0x1C32:2 ok")
except Exception as e:
    print("  write 0x1C32:2 ERR:", e)
m.config_dc()
sl.dc_sync(1, 10_000_000)
print("  after config_dc+dc_sync: 0x1C32[1]=%s" % sdo_u16(0x1C32, 1))
m.close()
