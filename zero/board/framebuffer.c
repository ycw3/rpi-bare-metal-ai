// Asks the firmware for a framebuffer: memory that it shows on the HDMI display.

#include "board/mailbox.h"
#include "hal.h"

#define TAG_ALLOCATE_BUFFER    0x00040001
#define TAG_GET_DISPLAY_SIZE   0x00040003
#define TAG_GET_PITCH          0x00040008
#define TAG_SET_PHYSICAL_SIZE  0x00048003
#define TAG_SET_VIRTUAL_SIZE   0x00048004
#define TAG_SET_DEPTH          0x00048005
#define TAG_SET_PIXEL_ORDER    0x00048006
#define TAG_SET_ALPHA_MODE     0x00048007
#define TAG_SET_VIRTUAL_OFFSET 0x00048009

#define PIXEL_ORDER_BGR 0 // blue in the lowest byte, so a pixel reads 0x__RRGGBB
#define ALPHA_IGNORED   2

#define BITS_PER_PIXEL  32
#define BYTES_PER_PIXEL (BITS_PER_PIXEL / 8)

#define FALLBACK_WIDTH  1280
#define FALLBACK_HEIGHT 720

// The firmware returns the GPU's view of an address. This gives the CPU's.
#define CPU_ADDRESS(gpu_address) ((gpu_address) & 0x3FFFFFFF)

// Parts of a mailbox message (see mailbox.h), with one or two values.
struct tag1 {
    uint32_t id, size, status, value;
};
struct tag2 {
    uint32_t id, size, status, values[2];
};
#define TAG1(id, value)          { id, 4, 0, value }
#define TAG2(id, value0, value1) { id, 8, 0, { value0, value1 } }

static void get_display_size(unsigned *width, unsigned *height)
{
    static volatile struct {
        uint32_t size, result;
        struct tag2 display;
        uint32_t end;
    } __attribute__((aligned(16))) message = {
        .size = sizeof message,
        .display = TAG2(TAG_GET_DISPLAY_SIZE, 0, 0),
    };

    *width = FALLBACK_WIDTH;
    *height = FALLBACK_HEIGHT;
    if (mailbox_call(&message.size) && message.display.values[0]
        && message.display.values[1]) {
        *width = message.display.values[0];
        *height = message.display.values[1];
    }
}

bool framebuffer_init(struct framebuffer *fb)
{
    unsigned width, height;
    get_display_size(&width, &height);

    // Sent as one message, so the firmware applies all of it at once. It handles
    // the tags in order, so the settings come before the allocation.
    struct message {
        uint32_t size, result;
        struct tag2 physical_size, virtual_size, virtual_offset;
        struct tag1 depth, pixel_order, alpha_mode;
        struct tag2 buffer; // in: alignment; out: address, size in bytes
        struct tag1 pitch;  // out: bytes per row
        uint32_t end;
    } __attribute__((aligned(16)));

    static volatile struct message message;
    message = (struct message){
        .size = sizeof message,
        .physical_size = TAG2(TAG_SET_PHYSICAL_SIZE, width, height),
        .virtual_size = TAG2(TAG_SET_VIRTUAL_SIZE, width, height),
        .virtual_offset = TAG2(TAG_SET_VIRTUAL_OFFSET, 0, 0),
        .depth = TAG1(TAG_SET_DEPTH, BITS_PER_PIXEL),
        .pixel_order = TAG1(TAG_SET_PIXEL_ORDER, PIXEL_ORDER_BGR),
        .alpha_mode = TAG1(TAG_SET_ALPHA_MODE, ALPHA_IGNORED),
        .buffer = TAG2(TAG_ALLOCATE_BUFFER, 4096, 0),
        .pitch = TAG1(TAG_GET_PITCH, 0),
    };

    // The firmware may answer with something other than what we asked for.
    if (!mailbox_call(&message.size) || message.depth.value != BITS_PER_PIXEL
        || message.buffer.values[0] == 0 || message.buffer.values[1] == 0
        || message.pitch.value == 0)
        return false;

    fb->pixels = (uint32_t *)CPU_ADDRESS(message.buffer.values[0]);
    fb->width = message.virtual_size.values[0];
    fb->height = message.virtual_size.values[1];
    fb->stride = message.pitch.value / BYTES_PER_PIXEL;
    return true;
}
