#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <objc/message.h>
#import <objc/runtime.h>

#include "awl_objc_bridge.h"

extern "C" {

// Private libobjc ARC C entrypoints declared in Apple's Objective-C ABI
// (publicly exported by /usr/lib/libobjc.A.dylib and emitted by Clang ARC).
void *objc_autoreleasePoolPush(void);
void objc_autoreleasePoolPop(void *pool);
id objc_retain(id obj);
void objc_release(id obj);

void *awl_objc_get_class(const char *name) {
  if (!name) return nullptr;
  return reinterpret_cast<void *>(objc_getClass(name));
}

void *awl_objc_sel(const char *name) {
  if (!name) return nullptr;
  return reinterpret_cast<void *>(sel_registerName(name));
}

void *awl_objc_autorelease_push(void) {
  return objc_autoreleasePoolPush();
}

void awl_objc_autorelease_pop(void *pool) {
  objc_autoreleasePoolPop(pool);
}

void *awl_objc_retain(void *obj) {
  return reinterpret_cast<void *>(objc_retain(reinterpret_cast<id>(obj)));
}

void awl_objc_release(void *obj) {
  objc_release(reinterpret_cast<id>(obj));
}

void *awl_objc_msg0(void *obj, void *sel) {
  if (!obj || !sel) return nullptr;
  auto fn = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend);
  return reinterpret_cast<void *>(fn(reinterpret_cast<id>(obj),
                                     reinterpret_cast<SEL>(sel)));
}

void *awl_objc_msg1_ptr(void *obj, void *sel, void *arg0) {
  if (!obj || !sel) return nullptr;
  auto fn = reinterpret_cast<id (*)(id, SEL, void *)>(objc_msgSend);
  return reinterpret_cast<void *>(fn(reinterpret_cast<id>(obj),
                                     reinterpret_cast<SEL>(sel), arg0));
}

void *awl_objc_msg1_i64(void *obj, void *sel, int64_t arg0) {
  if (!obj || !sel) return nullptr;
  auto fn = reinterpret_cast<id (*)(id, SEL, int64_t)>(objc_msgSend);
  return reinterpret_cast<void *>(fn(reinterpret_cast<id>(obj),
                                     reinterpret_cast<SEL>(sel), arg0));
}

int64_t awl_objc_msg0_i64(void *obj, void *sel) {
  if (!obj || !sel) return 0;
  auto fn = reinterpret_cast<int64_t (*)(id, SEL)>(objc_msgSend);
  return fn(reinterpret_cast<id>(obj), reinterpret_cast<SEL>(sel));
}

int64_t awl_objc_msg1_i64_ret_i64(void *obj, void *sel, int64_t arg0) {
  if (!obj || !sel) return 0;
  auto fn = reinterpret_cast<int64_t (*)(id, SEL, int64_t)>(objc_msgSend);
  return fn(reinterpret_cast<id>(obj), reinterpret_cast<SEL>(sel), arg0);
}

float awl_objc_msg0_f32(void *obj, void *sel) {
  if (!obj || !sel) return 0.0f;
  auto fn = reinterpret_cast<float (*)(id, SEL)>(objc_msgSend);
  return fn(reinterpret_cast<id>(obj), reinterpret_cast<SEL>(sel));
}

void awl_objc_msg1_f32_void(void *obj, void *sel, float arg0) {
  if (!obj || !sel) return;
  auto fn = reinterpret_cast<void (*)(id, SEL, float)>(objc_msgSend);
  fn(reinterpret_cast<id>(obj), reinterpret_cast<SEL>(sel), arg0);
}

void *awl_objc_msg2_i64_i64_ret_ptr(void *obj, void *sel, int64_t arg0, int64_t arg1) {
  if (!obj || !sel) return nullptr;
  auto fn = reinterpret_cast<id (*)(id, SEL, int64_t, int64_t)>(objc_msgSend);
  return reinterpret_cast<void *>(
      fn(reinterpret_cast<id>(obj), reinterpret_cast<SEL>(sel), arg0, arg1));
}

void *awl_objc_allocate_class_pair(const char *name, const char *super_name) {
  if (!name || !super_name) return nullptr;
  Class super_cls = objc_getClass(super_name);
  if (!super_cls) return nullptr;
  Class cls = objc_allocateClassPair(super_cls, name, 0);
  return reinterpret_cast<void *>(cls);
}

int32_t awl_objc_add_method_i64_i64(void *cls, const char *sel_name,
                                    int64_t (*imp)(void *, void *, int64_t)) {
  if (!cls || !sel_name || !imp) return 0;
  SEL sel = sel_registerName(sel_name);
  BOOL ok = class_addMethod(reinterpret_cast<Class>(cls), sel,
                            reinterpret_cast<IMP>(imp), "q@:q");
  return ok ? 1 : 0;
}

void awl_objc_register_class_pair(void *cls) {
  if (!cls) return;
  objc_registerClassPair(reinterpret_cast<Class>(cls));
}

void *awl_objc_nsstring_utf8(const char *utf8) {
  if (!utf8) return nullptr;
  NSString *s = [[NSString alloc] initWithUTF8String:utf8];
  return reinterpret_cast<void *>(s);
}

int64_t awl_objc_nsstring_length(void *nsstr) {
  if (!nsstr) return 0;
  NSString *s = reinterpret_cast<NSString *>(nsstr);
  return static_cast<int64_t>([s length]);
}

const char *awl_objc_nsstring_utf8_ptr(void *nsstr) {
  if (!nsstr) return "";
  NSString *s = reinterpret_cast<NSString *>(nsstr);
  return [s UTF8String];
}

double awl_appkit_probe_window(const char *title_utf8, double width, double height) {
  @autoreleasepool {
    NSRect frame = NSMakeRect(0.0, 0.0, width, height);
    NSWindowStyleMask style = NSWindowStyleMaskTitled |
                              NSWindowStyleMaskClosable |
                              NSWindowStyleMaskResizable;
    NSWindow *win = [[NSWindow alloc] initWithContentRect:frame
                                                styleMask:style
                                                  backing:NSBackingStoreBuffered
                                                    defer:YES];
    if (!win) return -1.0;
    NSString *title = [NSString stringWithUTF8String:(title_utf8 ? title_utf8 : "Awl")];
    [win setTitle:title];
    NSRect actual = [win contentRectForFrameRect:[win frame]];
    double w = static_cast<double>(actual.size.width);
    [win release];
    return w;
  }
}

}  // extern "C"

@interface AwlAppWindowDelegate : NSObject <NSApplicationDelegate> {
 @public
  id controller_;
  SEL action_sel_;
  int64_t value_;
  NSTextField *count_label_;
}
- (void)onButtonPressed:(id)sender;
@end

@implementation AwlAppWindowDelegate

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender {
  (void)sender;
  return YES;
}

- (void)onButtonPressed:(id)sender {
  (void)sender;
  if (controller_ && action_sel_) {
    auto fn = reinterpret_cast<int64_t (*)(id, SEL, int64_t)>(objc_msgSend);
    value_ = fn(controller_, action_sel_, value_);
  } else {
    value_ += 1;
  }
  if (count_label_) {
    [count_label_ setStringValue:[NSString stringWithFormat:@"Count: %lld", value_]];
  }
}

@end

extern "C" {

int32_t awl_appkit_run_counter_window(const char *title_utf8,
                                      const char *heading_utf8,
                                      const char *button_utf8,
                                      const char *controller_class,
                                      const char *selector_utf8,
                                      int64_t initial_value) {
  @autoreleasepool {
    NSApplication *app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];

    // Standard Cmd+Q application menu so the app behaves like a native Mac app.
    NSMenu *menubar = [[[NSMenu alloc] init] autorelease];
    NSMenuItem *app_menu_item = [[[NSMenuItem alloc] init] autorelease];
    [menubar addItem:app_menu_item];
    [app setMainMenu:menubar];
    NSMenu *app_menu = [[[NSMenu alloc] init] autorelease];
    NSString *quit_title =
        [NSString stringWithFormat:@"Quit %s", title_utf8 ? title_utf8 : "AwlApp"];
    NSMenuItem *quit_item =
        [[[NSMenuItem alloc] initWithTitle:quit_title
                                    action:@selector(terminate:)
                             keyEquivalent:@"q"] autorelease];
    [app_menu addItem:quit_item];
    [app_menu_item setSubmenu:app_menu];

    Class ctrl_cls = controller_class ? objc_getClass(controller_class) : Nil;
    id ctrl = ctrl_cls ? [[[ctrl_cls alloc] init] autorelease] : nil;

    AwlAppWindowDelegate *delegate = [[[AwlAppWindowDelegate alloc] init] autorelease];
    delegate->controller_ = ctrl;
    delegate->action_sel_ = selector_utf8 ? sel_registerName(selector_utf8) : nullptr;
    delegate->value_ = initial_value;
    [app setDelegate:delegate];

    NSRect frame = NSMakeRect(0.0, 0.0, 420.0, 220.0);
    NSWindowStyleMask style = NSWindowStyleMaskTitled |
                              NSWindowStyleMaskClosable |
                              NSWindowStyleMaskMiniaturizable;
    NSWindow *win = [[NSWindow alloc] initWithContentRect:frame
                                                styleMask:style
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    [win setReleasedWhenClosed:NO];
    [win setTitle:[NSString stringWithUTF8String:(title_utf8 ? title_utf8 : "Awl")]];
    [win center];

    NSView *content = [win contentView];

    NSTextField *heading =
        [[[NSTextField alloc] initWithFrame:NSMakeRect(24.0, 142.0, 372.0, 36.0)] autorelease];
    [heading setStringValue:[NSString stringWithUTF8String:(heading_utf8 ? heading_utf8 : "Hello from Awl!")]];
    [heading setBezeled:NO];
    [heading setDrawsBackground:NO];
    [heading setEditable:NO];
    [heading setSelectable:NO];
    [heading setAlignment:NSTextAlignmentCenter];
    [heading setFont:[NSFont boldSystemFontOfSize:22.0]];
    [content addSubview:heading];

    NSTextField *count_lbl =
        [[[NSTextField alloc] initWithFrame:NSMakeRect(24.0, 96.0, 372.0, 30.0)] autorelease];
    [count_lbl setStringValue:[NSString stringWithFormat:@"Count: %lld", initial_value]];
    [count_lbl setBezeled:NO];
    [count_lbl setDrawsBackground:NO];
    [count_lbl setEditable:NO];
    [count_lbl setSelectable:NO];
    [count_lbl setAlignment:NSTextAlignmentCenter];
    [count_lbl setFont:[NSFont monospacedDigitSystemFontOfSize:18.0 weight:NSFontWeightMedium]];
    [content addSubview:count_lbl];
    delegate->count_label_ = count_lbl;

    NSButton *btn =
        [[[NSButton alloc] initWithFrame:NSMakeRect(130.0, 34.0, 160.0, 38.0)] autorelease];
    [btn setTitle:[NSString stringWithUTF8String:(button_utf8 ? button_utf8 : "Increment (+1)")]];
    [btn setBezelStyle:NSBezelStyleRounded];
    [btn setTarget:delegate];
    [btn setAction:@selector(onButtonPressed:)];
    [content addSubview:btn];

    const char *smoke = getenv("AWL_APP_SMOKE_TEST");
    if (smoke && smoke[0] == '1') {
      [btn performClick:nil];
      int64_t final_v = delegate->value_;
      fprintf(stdout, "SMOKE_OK count=%lld label=%s\n",
              static_cast<long long>(final_v),
              [[count_lbl stringValue] UTF8String]);
      fflush(stdout);
      [win close];
      [app setDelegate:nil];
      [win release];
      return final_v == (initial_value + 1) ? 0 : 1;
    }

    [win makeKeyAndOrderFront:nil];
    [app activateIgnoringOtherApps:YES];
    [app run];
    [app setDelegate:nil];
    [win release];
    return 0;
  }
}

}  // extern "C"
