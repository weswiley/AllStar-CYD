#include "tls_memory.h"
#include <Arduino.h>
#include <atomic>
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "mbedtls/platform.h"

namespace tlsMemory {
namespace {
constexpr uint32_t external=MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
constexpr uint32_t internal=MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
std::atomic<unsigned> largeExternal{0}, failures{0};

void *allocate(size_t count,size_t size) {
  if (size && count>SIZE_MAX/size) return nullptr;
  // Prefer PSRAM for the two TLS record buffers and other large blocks.
  // Keep small allocations internal when possible. Both heaps use heap_caps_free.
  bool large=count*size>=4096;
  void *p=heap_caps_calloc_prefer(count,size,2,large?external:internal,large?internal:external);
  if (!p) ++failures;
  else if (large && esp_ptr_external_ram(p)) ++largeExternal;
  return p;
}
}

void begin() {
  // Set once before Wi-Fi, MicroLink or the AllScan worker starts.
  if (!psramFound() || mbedtls_platform_set_calloc_free(allocate,heap_caps_free)!=0) {
    Serial0.println("TLS PSRAM unavailable");
    return;
  }
  // Exercise the linked mbedTLS allocator with two concurrent record-sized blocks.
  void *a=mbedtls_calloc(1,17408);
  void *b=mbedtls_calloc(1,17408);
  bool ok=a && b && esp_ptr_external_ram(a) && esp_ptr_external_ram(b);
  mbedtls_free(b);
  mbedtls_free(a);
  largeExternal=0;
  Serial0.println(ok?"TLS PSRAM probe passed":"TLS PSRAM probe failed");
}

void report() {
  Serial0.printf("TLS external=%u failed=%u internalMax=%u psramMax=%u\n",
                 largeExternal.load(),failures.load(),
                 unsigned(heap_caps_get_largest_free_block(internal)),
                 unsigned(heap_caps_get_largest_free_block(external)));
}
}
