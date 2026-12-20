#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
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

@interface AwlGlassBackdropView : NSView
@end

@implementation AwlGlassBackdropView
- (void)drawRect:(NSRect)dirtyRect {
  (void)dirtyRect;
  NSRect b = [self bounds];
  // Rich vibrant gradient backdrop so real Liquid Glass refraction & specular
  // highlights are immediately visible across the window.
  NSColor *c0 = [NSColor colorWithSRGBRed:0.09 green:0.14 blue:0.28 alpha:1.0];
  NSColor *c1 = [NSColor colorWithSRGBRed:0.16 green:0.35 blue:0.58 alpha:1.0];
  NSColor *c2 = [NSColor colorWithSRGBRed:0.42 green:0.24 blue:0.56 alpha:1.0];
  NSGradient *grad = [[[NSGradient alloc] initWithColors:@[c0, c1, c2]] autorelease];
  [grad drawInRect:b angle:38.0];

  // Soft luminous orbs behind the glass cards to showcase refractive lensing.
  NSGradient *orb1 = [[[NSGradient alloc]
      initWithStartingColor:[NSColor colorWithSRGBRed:0.30 green:0.85 blue:0.95 alpha:0.55]
                endingColor:[NSColor colorWithSRGBRed:0.30 green:0.85 blue:0.95 alpha:0.0]]
      autorelease];
  [orb1 drawInBezierPath:[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(-30, 120, 260, 260)]
      relativeCenterPosition:NSZeroPoint];

  NSGradient *orb2 = [[[NSGradient alloc]
      initWithStartingColor:[NSColor colorWithSRGBRed:0.98 green:0.48 blue:0.65 alpha:0.50]
                endingColor:[NSColor colorWithSRGBRed:0.98 green:0.48 blue:0.65 alpha:0.0]]
      autorelease];
  [orb2 drawInBezierPath:[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(240, -20, 280, 280)]
      relativeCenterPosition:NSZeroPoint];
}
@end

@interface AwlGlassWindowDelegate : NSObject <NSApplicationDelegate> {
 @public
  id controller_;
  SEL inc_sel_;
  SEL dec_sel_;
  int64_t value_;
  BOOL is_clear_;
  NSTextField *count_label_;
  NSTextField *style_label_;
  NSMutableArray *glass_views_;
}
- (void)onIncrement:(id)sender;
- (void)onDecrement:(id)sender;
- (void)onToggleGlassStyle:(id)sender;
@end

@implementation AwlGlassWindowDelegate

- (void)dealloc {
  [glass_views_ release];
  [super dealloc];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender {
  (void)sender;
  return YES;
}

- (void)refreshLabels {
  if (count_label_) {
    [count_label_ setStringValue:[NSString stringWithFormat:@"%lld", value_]];
  }
  if (style_label_) {
    [style_label_ setStringValue:(is_clear_ ? @"NSGlassEffectView • Clear"
                                            : @"NSGlassEffectView • Regular")];
  }
}

- (void)onIncrement:(id)sender {
  (void)sender;
  if (controller_ && inc_sel_) {
    auto fn = reinterpret_cast<int64_t (*)(id, SEL, int64_t)>(objc_msgSend);
    value_ = fn(controller_, inc_sel_, value_);
  } else {
    value_ += 1;
  }
  [self refreshLabels];
}

- (void)onDecrement:(id)sender {
  (void)sender;
  if (controller_ && dec_sel_) {
    auto fn = reinterpret_cast<int64_t (*)(id, SEL, int64_t)>(objc_msgSend);
    value_ = fn(controller_, dec_sel_, value_);
  } else {
    value_ -= 1;
  }
  [self refreshLabels];
}

- (void)onToggleGlassStyle:(id)sender {
  (void)sender;
  is_clear_ = !is_clear_;
  if (@available(macOS 26.0, *)) {
    NSGlassEffectViewStyle st =
        is_clear_ ? NSGlassEffectViewStyleClear : NSGlassEffectViewStyleRegular;
    for (id v in glass_views_) {
      if ([v isKindOfClass:[NSGlassEffectView class]]) {
        [(NSGlassEffectView *)v setStyle:st];
      }
    }
  }
  [self refreshLabels];
}

@end

extern "C" {

int32_t awl_appkit_run_glass_window(const char *title_utf8,
                                    const char *heading_utf8,
                                    const char *subtitle_utf8,
                                    const char *controller_class,
                                    double corner_radius,
                                    int32_t start_clear,
                                    int32_t interactive,
                                    int64_t initial_value) {
  @autoreleasepool {
    NSApplication *app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];

    // Standard macOS Cmd+Q menu bar
    NSMenu *menubar = [[[NSMenu alloc] init] autorelease];
    NSMenuItem *app_menu_item = [[[NSMenuItem alloc] init] autorelease];
    [menubar addItem:app_menu_item];
    [app setMainMenu:menubar];
    NSMenu *app_menu = [[[NSMenu alloc] init] autorelease];
    NSString *quit_title =
        [NSString stringWithFormat:@"Quit %s", title_utf8 ? title_utf8 : "AwlGlass"];
    [app_menu addItem:[[[NSMenuItem alloc] initWithTitle:quit_title
                                                  action:@selector(terminate:)
                                           keyEquivalent:@"q"] autorelease]];
    [app_menu_item setSubmenu:app_menu];

    Class ctrl_cls = controller_class ? objc_getClass(controller_class) : Nil;
    id ctrl = ctrl_cls ? [[[ctrl_cls alloc] init] autorelease] : nil;

    AwlGlassWindowDelegate *delegate = [[[AwlGlassWindowDelegate alloc] init] autorelease];
    delegate->controller_ = ctrl;
    delegate->inc_sel_ = sel_registerName("increment:");
    delegate->dec_sel_ = sel_registerName("decrement:");
    delegate->value_ = initial_value;
    delegate->is_clear_ = (start_clear != 0);
    delegate->glass_views_ = [[NSMutableArray alloc] init];
    [app setDelegate:delegate];

    NSRect frame = NSMakeRect(0.0, 0.0, 480.0, 320.0);
    NSWindowStyleMask style = NSWindowStyleMaskTitled |
                              NSWindowStyleMaskClosable |
                              NSWindowStyleMaskMiniaturizable |
                              NSWindowStyleMaskFullSizeContentView;
    NSWindow *win = [[NSWindow alloc] initWithContentRect:frame
                                                styleMask:style
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    [win setReleasedWhenClosed:NO];
    [win setTitle:[NSString stringWithUTF8String:(title_utf8 ? title_utf8 : "Awl Liquid Glass")]];
    [win setTitleVisibility:NSWindowTitleHidden];
    [win setTitlebarAppearsTransparent:YES];
    [win setMovableByWindowBackground:YES];
    [win center];

    AwlGlassBackdropView *backdrop =
        [[[AwlGlassBackdropView alloc] initWithFrame:frame] autorelease];
    [win setContentView:backdrop];

    const char *glass_cls_name = "NSVisualEffectView";
    const char *container_cls_name = "NSView";
    int interactive_active = 0;

    NSView *stage = [[[NSView alloc] initWithFrame:frame] autorelease];
    if (@available(macOS 26.0, *)) {
      NSGlassEffectContainerView *container =
          [[[NSGlassEffectContainerView alloc] initWithFrame:frame] autorelease];
      [container setSpacing:18.0];
      [container setContentView:stage];
      [backdrop addSubview:container];
      container_cls_name = "NSGlassEffectContainerView";
    } else {
      [backdrop addSubview:stage];
    }

    auto make_glass_card = [&](NSRect rect, CGFloat radius, NSColor *tint,
                               NSView *inner) -> NSView * {
      if (@available(macOS 26.0, *)) {
        NSGlassEffectView *gv = [[[NSGlassEffectView alloc] initWithFrame:rect] autorelease];
        [gv setCornerRadius:radius];
        [gv setStyle:(delegate->is_clear_ ? NSGlassEffectViewStyleClear
                                          : NSGlassEffectViewStyleRegular)];
        if (tint) [gv setTintColor:tint];
        if (@available(macOS 27.0, *)) {
          [gv setEffectIsInteractive:(interactive != 0)];
          interactive_active = [gv effectIsInteractive] ? 1 : 0;
        }
        [gv setContentView:inner];
        [delegate->glass_views_ addObject:gv];
        glass_cls_name = "NSGlassEffectView";
        return gv;
      } else {
        NSVisualEffectView *vev =
            [[[NSVisualEffectView alloc] initWithFrame:rect] autorelease];
        [vev setMaterial:NSVisualEffectMaterialHUDWindow];
        [vev setBlendingMode:NSVisualEffectBlendingModeWithinWindow];
        [vev setState:NSVisualEffectStateActive];
        [vev setWantsLayer:YES];
        [[vev layer] setCornerRadius:radius];
        [[vev layer] setMasksToBounds:YES];
        [inner setFrame:[vev bounds]];
        [vev addSubview:inner];
        return vev;
      }
    };

    // 1. Hero Liquid Glass card
    NSRect hero_rect = NSMakeRect(34.0, 114.0, 412.0, 162.0);
    NSView *hero_inner =
        [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 412.0, 162.0)] autorelease];

    NSTextField *heading =
        [[[NSTextField alloc] initWithFrame:NSMakeRect(16, 114, 380, 32)] autorelease];
    [heading setStringValue:[NSString stringWithUTF8String:(heading_utf8 ? heading_utf8 : "Awl Liquid Glass")]];
    [heading setBezeled:NO];
    [heading setDrawsBackground:NO];
    [heading setEditable:NO];
    [heading setSelectable:NO];
    [heading setAlignment:NSTextAlignmentCenter];
    [heading setTextColor:[NSColor whiteColor]];
    [heading setFont:[NSFont systemFontOfSize:22.0 weight:NSFontWeightSemibold]];
    [hero_inner addSubview:heading];

    NSTextField *sub =
        [[[NSTextField alloc] initWithFrame:NSMakeRect(16, 92, 380, 20)] autorelease];
    [sub setStringValue:[NSString stringWithUTF8String:(subtitle_utf8 ? subtitle_utf8 : "Native ARM64 • Zero Swift Runtime")]];
    [sub setBezeled:NO];
    [sub setDrawsBackground:NO];
    [sub setEditable:NO];
    [sub setSelectable:NO];
    [sub setAlignment:NSTextAlignmentCenter];
    [sub setTextColor:[NSColor colorWithWhite:1.0 alpha:0.78]];
    [sub setFont:[NSFont systemFontOfSize:12.5 weight:NSFontWeightRegular]];
    [hero_inner addSubview:sub];

    NSTextField *count_lbl =
        [[[NSTextField alloc] initWithFrame:NSMakeRect(16, 36, 380, 52)] autorelease];
    [count_lbl setBezeled:NO];
    [count_lbl setDrawsBackground:NO];
    [count_lbl setEditable:NO];
    [count_lbl setSelectable:NO];
    [count_lbl setAlignment:NSTextAlignmentCenter];
    [count_lbl setTextColor:[NSColor whiteColor]];
    [count_lbl setFont:[NSFont monospacedDigitSystemFontOfSize:42.0 weight:NSFontWeightBold]];
    [hero_inner addSubview:count_lbl];
    delegate->count_label_ = count_lbl;

    NSTextField *style_lbl =
        [[[NSTextField alloc] initWithFrame:NSMakeRect(16, 12, 380, 18)] autorelease];
    [style_lbl setBezeled:NO];
    [style_lbl setDrawsBackground:NO];
    [style_lbl setEditable:NO];
    [style_lbl setSelectable:NO];
    [style_lbl setAlignment:NSTextAlignmentCenter];
    [style_lbl setTextColor:[NSColor colorWithWhite:1.0 alpha:0.68]];
    [style_lbl setFont:[NSFont systemFontOfSize:11.0 weight:NSFontWeightMedium]];
    [hero_inner addSubview:style_lbl];
    delegate->style_label_ = style_lbl;
    [delegate refreshLabels];

    [stage addSubview:make_glass_card(hero_rect, static_cast<CGFloat>(corner_radius),
                                      nil, hero_inner)];

    // 2. Interactive Liquid Glass pill buttons inside NSGlassEffectContainerView
    auto make_pill_button = [&](NSRect rect, NSString *label, NSColor *tint,
                                SEL action) -> NSButton * {
      NSButton *btn =
          [[[NSButton alloc] initWithFrame:NSMakeRect(0, 0, rect.size.width, rect.size.height)]
              autorelease];
      [btn setTitle:label];
      [btn setBordered:NO];
      [btn setFont:[NSFont systemFontOfSize:14.0 weight:NSFontWeightSemibold]];
      [btn setContentTintColor:[NSColor whiteColor]];
      if (@available(macOS 26.0, *)) {
        [btn setBezelStyle:NSBezelStyleGlass];
      }
      [btn setTarget:delegate];
      [btn setAction:action];
      [stage addSubview:make_glass_card(rect, rect.size.height * 0.5, tint, btn)];
      return btn;
    };

    NSButton *dec_btn = make_pill_button(NSMakeRect(34.0, 38.0, 108.0, 44.0),
                                         @"− 1", nil, @selector(onDecrement:));
    NSButton *inc_btn = make_pill_button(
        NSMakeRect(156.0, 38.0, 134.0, 44.0), @"+ 1",
        [[NSColor systemBlueColor] colorWithAlphaComponent:0.42],
        @selector(onIncrement:));
    NSButton *mode_btn = make_pill_button(NSMakeRect(304.0, 38.0, 142.0, 44.0),
                                          @"Regular / Clear", nil,
                                          @selector(onToggleGlassStyle:));

    const char *smoke = getenv("AWL_APP_SMOKE_TEST");
    if (smoke && smoke[0] == '1') {
      [inc_btn performClick:nil];
      [inc_btn performClick:nil];
      [dec_btn performClick:nil];
      [mode_btn performClick:nil];
      int64_t final_v = delegate->value_;
      fprintf(stdout,
              "GLASS_SMOKE_OK glass=%s container=%s interactive=%d count=%lld style=%s\n",
              glass_cls_name, container_cls_name, interactive_active,
              static_cast<long long>(final_v),
              [[style_lbl stringValue] UTF8String]);
      fflush(stdout);
      [win close];
      [app setDelegate:nil];
      [win release];
      return (final_v == (initial_value + 1) &&
              strcmp(glass_cls_name, "NSGlassEffectView") == 0)
                 ? 0
                 : 1;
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
