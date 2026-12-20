#ifndef AWL_OBJC_BRIDGE_H
#define AWL_OBJC_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Public-ABI Objective-C runtime bridge (links dynamically to Apple's
// /usr/lib/libobjc.A.dylib; never accesses private isa_t/SideTable/cache_t).

void *awl_objc_get_class(const char *name);
void *awl_objc_sel(const char *name);
void *awl_objc_autorelease_push(void);
void awl_objc_autorelease_pop(void *pool);
void *awl_objc_retain(void *obj);
void awl_objc_release(void *obj);

void *awl_objc_msg0(void *obj, void *sel);
void *awl_objc_msg1_ptr(void *obj, void *sel, void *arg0);
void *awl_objc_msg1_i64(void *obj, void *sel, int64_t arg0);
int64_t awl_objc_msg0_i64(void *obj, void *sel);
int64_t awl_objc_msg1_i64_ret_i64(void *obj, void *sel, int64_t arg0);
float awl_objc_msg0_f32(void *obj, void *sel);
void awl_objc_msg1_f32_void(void *obj, void *sel, float arg0);
void *awl_objc_msg2_i64_i64_ret_ptr(void *obj, void *sel, int64_t arg0, int64_t arg1);

// Dynamic class registration using public objc_allocateClassPair /
// class_addMethod / objc_registerClassPair (satisfies libobjc CFI).
void *awl_objc_allocate_class_pair(const char *name, const char *super_name);
int32_t awl_objc_add_method_i64_i64(void *cls, const char *sel_name,
                                    int64_t (*imp)(void *, void *, int64_t));
void awl_objc_register_class_pair(void *cls);

// Foundation / AppKit convenience bridge helpers (implemented via public APIs)
void *awl_objc_nsstring_utf8(const char *utf8);
int64_t awl_objc_nsstring_length(void *nsstr);
const char *awl_objc_nsstring_utf8_ptr(void *nsstr);

// Native AppKit window verification helper (creates a real NSWindow using
// AppKit public APIs and returns its backing frame width or negative on failure).
double awl_appkit_probe_window(const char *title_utf8, double width, double height);

// Launches a real native macOS AppKit GUI window backed by an Awl @objc
// controller class (`controller_class` implementing `-(int64_t)<sel_name>:(int64_t)`).
// If environment variable AWL_APP_SMOKE_TEST=1 is set, performs one programmatic
// click, prints the updated counter value, and exits cleanly with 0.
int32_t awl_appkit_run_counter_window(const char *title_utf8,
                                      const char *heading_utf8,
                                      const char *button_utf8,
                                      const char *controller_class,
                                      const char *selector_utf8,
                                      int64_t initial_value);

// Launches a native macOS 26/27 Liquid Glass AppKit window using
// NSGlassEffectView, NSGlassEffectContainerView, and NSBezelStyleGlass.
// Dispatches +1/-1 actions to an Awl @objc controller class implementing
// `-(int64_t)increment:(int64_t)` and `-(int64_t)decrement:(int64_t)`.
int32_t awl_appkit_run_glass_window(const char *title_utf8,
                                    const char *heading_utf8,
                                    const char *subtitle_utf8,
                                    const char *controller_class,
                                    double corner_radius,
                                    int32_t start_clear,
                                    int32_t interactive,
                                    int64_t initial_value);

#ifdef __cplusplus
}
#endif

#endif  // AWL_OBJC_BRIDGE_H
