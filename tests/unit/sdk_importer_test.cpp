#include <cstdio>
#include <string>

#include "SdkImporter.h"
#include "test_harness.h"

using namespace awl;

static std::string find_sdk() {
  FILE *p = popen("xcrun --sdk macosx --show-sdk-path 2>/dev/null", "r");
  if (!p) return "";
  char buf[1024];
  std::string out;
  while (fgets(buf, sizeof(buf), p)) out += buf;
  pclose(p);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}

AWL_TEST(sdk_importer_reads_real_apple_foundation_declarations) {
  std::string sdk = find_sdk();
  AWL_CHECK(!sdk.empty());

  SdkImportResult res = import_apple_sdk_header(
      sdk, "#import <Foundation/NSString.h>\n");
  if (!res.ok) {
    std::cerr << "SdkImporter error: " << res.error << "\n";
  }
  AWL_CHECK(res.ok);

  bool found_nsstring = false;
  bool found_length = false;
  bool found_utf8 = false;
  for (const auto &cls : res.objc_classes) {
    if (cls.name == "NSString") {
      found_nsstring = true;
      AWL_CHECK_EQ(cls.superclass, "NSObject");
      for (const auto &m : cls.methods) {
        if (m.selector == "length") found_length = true;
        if (m.selector == "UTF8String") found_utf8 = true;
      }
    }
  }
  AWL_CHECK(found_nsstring);
  AWL_CHECK(found_length);
  AWL_CHECK(found_utf8);
}

AWL_TEST(sdk_importer_rejects_malformed_sdk_header) {
  std::string sdk = find_sdk();
  AWL_CHECK(!sdk.empty());
  SdkImportResult res = import_apple_sdk_header(
      sdk, "#import <NonExistentFrameworkAwl/Missing.h>\n");
  AWL_CHECK(!res.ok);
  AWL_CHECK(!res.error.empty());
}

int main() { return awl::test::run_all_tests(); }
