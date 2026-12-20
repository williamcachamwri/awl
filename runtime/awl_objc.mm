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
