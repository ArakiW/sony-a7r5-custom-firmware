#ifndef R5_UI_PREVIEW_H
#define R5_UI_PREVIEW_H
#include "preview_core.h"
#include "r5_aspect_state.h"

/* Two native shooting-page families, six canvases each. These are owned
 * widget parameters, never retained model accessor pointers. */
struct r5_ui_guide_slot {
    unsigned char *parameter;
    uint32_t generation, token, route, format;
};
_Static_assert(sizeof(struct r5_ui_guide_slot) == 24u, "replay_ui.py ABI requires 24-byte slot");
extern struct r5_ui_guide_slot r5_ui_guides[12];
static inline unsigned r5_ui_selection_id(uint32_t token) {
    unsigned id = token & 7u;
    return (token & 8u) && id >= 4u ? id : 0;
}
void r5_ui_guide_unregister(void *owner);
void r5_ui_draw_sprite(void *widget, const r5_ui_rect *rectangles);
void r5_ui_draw_pro_overlays(void *owner, unsigned slot_idx, const r5_ui_rect *vp,
                             unsigned dir, unsigned flip);
void r5_ui_destroy_pro_slot(void *owner, unsigned slot_idx);
int r5_ui_slot_is_dirty(unsigned slot_idx);
int r5_ui_page_has_dirty_slots(unsigned page);
void r5_ui_gui_tick(void);
void r5_ui_get_diag(uint32_t out[6]);
void r5_ui_draw_get_diag(uint32_t out[3]);
#endif
