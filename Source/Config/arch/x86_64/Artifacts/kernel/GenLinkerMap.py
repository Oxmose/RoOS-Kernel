LOW_AP_STARTUP_OFFSET = 0x00008000
BIOS_CALL_REGION_OFFSET = 0x00009000
LOW_STARTUP_OFFSET = 0x00100000
KERNEL_OFFSET = 0xFFFFFFFF80000000


LOW_AP_STARTUP_CODE_SIZE = 1 * 1024
BIOS_CALL_REGION_SIZE = 28 * 1024
LOW_STARTUP_CODE_SIZE = 4 * 1024
KERNEL_MB_DATA_SIZE = 16 * 1024
KERNEL_CODE_SIZE = 512 * 1024
KERNEL_RO_DATA_SIZE = 256 * 1024
KERNEL_RW_DATA_SIZE = 512 * 1024
KERNEL_STACKS_SIZE = 128 * 1024
KERNEL_NON_FREE_HEAP_SIZE = 256 * 1024
KERNEL_HEAP_SIZE = 256 * 1024
KERNEL_END_PAGE_SIZE = 1 * 1024
KERNEL_TEST_BUFFER_SIZE= 256 * 1024
KERNEL_RAMDISK_SIZE = 512 * 1024

def PrintSize(size):
    if size >= 1024 * 1024:
        return f"{size // (1024 * 1024)}M"
    elif size >= 1024:
        return f"{size // 1024}K"
    else:
        return f"{size}B"

if __name__ == "__main__":
    print("MEMORY")
    print("{")
    print(f"    LOW_AP_STARTUP_CODE (rx) :   ORIGIN = 0x{LOW_AP_STARTUP_OFFSET:016x},    LENGTH = " + PrintSize(LOW_AP_STARTUP_CODE_SIZE))
    print(f"    BIOS_CALL_REGION    (rx) :   ORIGIN = 0x{BIOS_CALL_REGION_OFFSET:016x},    LENGTH = " + PrintSize(BIOS_CALL_REGION_SIZE))
    print(f"    LOW_STARTUP_CODE    (rx) :   ORIGIN = 0x{LOW_STARTUP_OFFSET:016x},    LENGTH = " + PrintSize(LOW_STARTUP_CODE_SIZE))
    print(f"")

    currentOffset = KERNEL_OFFSET + LOW_STARTUP_OFFSET + LOW_STARTUP_CODE_SIZE

    print(f"    KERNEL_CODE         (rx) :   ORIGIN = 0x{currentOffset:016x},    LENGTH = " + PrintSize(KERNEL_CODE_SIZE))
    currentOffset += KERNEL_CODE_SIZE

    print(f"    KERNEL_MB_DATA      (r)  :   ORIGIN = 0x{currentOffset:016x},    LENGTH = " + PrintSize(KERNEL_MB_DATA_SIZE))
    currentOffset += KERNEL_MB_DATA_SIZE

    print(f"    KERNEL_RO_DATA      (r)  :   ORIGIN = 0x{currentOffset:016x},    LENGTH = " + PrintSize(KERNEL_RO_DATA_SIZE))
    currentOffset += KERNEL_RO_DATA_SIZE

    print(f"    KERNEL_RW_DATA      (rw) :   ORIGIN = 0x{currentOffset:016x},    LENGTH = " + PrintSize(KERNEL_RW_DATA_SIZE))
    currentOffset += KERNEL_RW_DATA_SIZE

    print(f"")
    print(f"    /* 1 page / frame left blank to catch overflow */")
    print(f"    KERNEL_STACKS       (rw) :   ORIGIN = 0x{currentOffset:016x},    LENGTH = " + PrintSize(KERNEL_STACKS_SIZE))
    currentOffset += KERNEL_STACKS_SIZE

    print(f"")
    print(f"    /* 1 page / frame left blank to catch overflow */")
    print(f"    KERNEL_NON_FREE_HEAP(rw) :   ORIGIN = 0x{currentOffset:016x},    LENGTH = " + PrintSize(KERNEL_NON_FREE_HEAP_SIZE))
    currentOffset += KERNEL_NON_FREE_HEAP_SIZE

    print(f"    KERNEL_HEAP         (rw) :   ORIGIN = 0x{currentOffset:016x},    LENGTH = " + PrintSize(KERNEL_HEAP_SIZE))
    currentOffset += KERNEL_HEAP_SIZE

    print(f"")
    print(f"    /* 1 page / frame left blank to catch overflow */")
    print(f"    KERNEL_END_PAGE     (r)  :   ORIGIN = 0x{currentOffset:016x},    LENGTH = " + PrintSize(KERNEL_END_PAGE_SIZE))
    currentOffset += KERNEL_END_PAGE_SIZE

    print(f"")
    print(f"    KERNEL_TEST_BUFFER  (rw) :   ORIGIN = 0x{currentOffset:016x},    LENGTH = " + PrintSize(KERNEL_TEST_BUFFER_SIZE))
    currentOffset += KERNEL_TEST_BUFFER_SIZE

    print(f"")
    print(f"    KERNEL_RAMDISK      (rw) :   ORIGIN = 0x{currentOffset:016x},    LENGTH = " + PrintSize(KERNEL_RAMDISK_SIZE))
    currentOffset += KERNEL_RAMDISK_SIZE
    print("}")