// Inspect only registry globals. Do not take the seat from another input method.
#include <string.h>
#include <wayland-client.h>
static int seat, method, keyboard;
static void advertised(void *p, struct wl_registry *r, uint32_t name, const char *iface, uint32_t version) {
    if (!strcmp(iface,"wl_seat") && version >= 5) seat=1;
    if (!strcmp(iface,"zwp_input_method_manager_v2")) method=1;
    if (!strcmp(iface,"zwp_virtual_keyboard_manager_v1")) keyboard=1;
}
static void removed(void *p, struct wl_registry *r, uint32_t name) {}
int main(void) {
    struct wl_display *d=wl_display_connect(NULL);
    if(!d) return 2;
    struct wl_registry *r=wl_display_get_registry(d);
    const struct wl_registry_listener listener={advertised,removed};
    wl_registry_add_listener(r,&listener,NULL);
    int ok=wl_display_roundtrip(d)>=0 && seat && method && keyboard;
    wl_registry_destroy(r);
    wl_display_disconnect(d);
    return ok?0:3;
}
