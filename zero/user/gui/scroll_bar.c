// Scroll bars: an arrow at each end, and a box between them that shows the position.

#include "widget.h"

enum { NOTHING, ARROW_BACK, ARROW_FORWARD, PAGE_BACK, PAGE_FORWARD, BOX };

// How often an arrow that is held down moves the position.
#define REPEAT_MS 60

// The following work with positions along the bar, whichever direction it has.

static int length_of(const struct scroll_bar *bar)
{
    return bar->is_horizontal ? bar->place.width : bar->place.height;
}

static struct rect part_at(const struct scroll_bar *bar, int start, int length)
{
    struct rect r = bar->place;
    return bar->is_horizontal ? rect_make(r.x + start, r.y, length, r.height)
                              : rect_make(r.x, r.y + start, r.width, length);
}

static int last_position(const struct scroll_bar *bar)
{
    int last = bar->total - bar->visible;
    return last > 0 ? last : 0;
}

// The space in which the box moves, and where it starts at the moment.
static int room_for_box(const struct scroll_bar *bar)
{
    int room = length_of(bar) - 3 * SCROLL_BAR_WIDTH;
    return room > 0 ? room : 0;
}

static int box_start(const struct scroll_bar *bar)
{
    int last = last_position(bar);
    return SCROLL_BAR_WIDTH + (last ? (long long)room_for_box(bar) * bar->position / last : 0);
}

static void draw_arrow(const struct scroll_bar *bar, struct bitmap *to, int start, bool is_back)
{
    struct rect r = part_at(bar, start, SCROLL_BAR_WIDTH);
    draw_fill(to, r, SILVER);
    draw_outline(to, r, BLACK);
    int part = is_back ? ARROW_BACK : ARROW_FORWARD;
    if (bar->held_part == part)
        draw_sunken(to, rect_shrink(r, 1), 1);
    else
        draw_raised(to, rect_shrink(r, 1), 1);

    uint32_t color = last_position(bar) ? BLACK : GRAY;
    int middle_x = r.x + r.width / 2, middle_y = r.y + r.height / 2;
    for (int i = 0; i < 4; i++) {
        int along = is_back ? i - 2 : 2 - i; // the tip first
        if (bar->is_horizontal)
            draw_fill(to, rect_make(middle_x + along, middle_y - i, 1, 2 * i + 1), color);
        else
            draw_fill(to, rect_make(middle_x - i, middle_y + along, 2 * i + 1, 1), color);
    }
}

void scroll_bar_draw(const struct scroll_bar *bar, struct bitmap *to)
{
    draw_fill(to, bar->place, 0xDFDFDF);
    draw_outline(to, bar->place, BLACK);
    draw_arrow(bar, to, 0, true);
    draw_arrow(bar, to, length_of(bar) - SCROLL_BAR_WIDTH, false);
    if (last_position(bar) && length_of(bar) >= 3 * SCROLL_BAR_WIDTH) {
        struct rect box = part_at(bar, box_start(bar), SCROLL_BAR_WIDTH);
        draw_fill(to, box, SILVER);
        draw_outline(to, box, BLACK);
        draw_raised(to, rect_shrink(box, 1), 1);
    }
}

bool scroll_bar_move(struct scroll_bar *bar, int position)
{
    int last = last_position(bar), before = bar->position;
    bar->position = position < 0 ? 0 : position > last ? last : position;
    return bar->position != before;
}

static void move_and_tell(struct scroll_bar *bar, int position)
{
    if (scroll_bar_move(bar, position) && bar->changed)
        bar->changed(bar->owner);
}

static void step(void *data)
{
    struct scroll_bar *bar = data;
    int page = bar->visible > bar->step ? bar->visible - bar->step : bar->step;
    static const int directions[] = { 0, -1, 1, -1, 1, 0 };
    bool is_page = bar->held_part == PAGE_BACK || bar->held_part == PAGE_FORWARD;
    move_and_tell(bar, bar->position + directions[bar->held_part] * (is_page ? page : bar->step));
}

static int find_part(const struct scroll_bar *bar, int at)
{
    if (at < SCROLL_BAR_WIDTH)
        return ARROW_BACK;
    if (at >= length_of(bar) - SCROLL_BAR_WIDTH)
        return ARROW_FORWARD;
    int start = box_start(bar);
    return at < start ? PAGE_BACK : at >= start + SCROLL_BAR_WIDTH ? PAGE_FORWARD : BOX;
}

void scroll_bar_release(struct scroll_bar *bar)
{
    gui_stop(step, bar);
    bar->held_part = NOTHING;
}

void scroll_bar_mouse(struct scroll_bar *bar, const struct mouse_event *event)
{
    int at = bar->is_horizontal ? event->x - bar->place.x : event->y - bar->place.y;
    switch (event->action) {
    case MOUSE_DOWN:
    case MOUSE_DOUBLE:
        bar->held_part = find_part(bar, at);
        bar->grabbed_at = at - box_start(bar);
        step(bar);
        if (bar->held_part == ARROW_BACK || bar->held_part == ARROW_FORWARD)
            gui_every(REPEAT_MS, step, bar);
        break;
    case MOUSE_MOVE:
        if (bar->held_part == BOX && room_for_box(bar)) {
            int start = at - bar->grabbed_at - SCROLL_BAR_WIDTH;
            move_and_tell(bar, (long long)start * last_position(bar) / room_for_box(bar));
        }
        break;
    case MOUSE_UP:
        scroll_bar_release(bar);
        if (bar->changed)
            bar->changed(bar->owner); // the arrow looks different now
        break;
    default:
        break;
    }
}
