#pragma once

// Snapshot at cfg_init so an F1 change cannot resize a running allocator.
int cfg_low_memory(void);

#define LOW_HEAP_BLOCK (16ull << 20)
#define LOW_UPLOAD_BLOCK (4ull << 20)
#define LOW_RELEASED_BYTES (16ull << 20)
