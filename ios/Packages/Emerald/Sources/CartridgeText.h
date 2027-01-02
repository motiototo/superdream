#pragma once
#include "BagText.h"
#include "EmeraldVersion.h"

// Read short English labels from the current cartridge on the display
// thread. Bound both the input span and the UTF-8 output. No borrowed
// pointer crosses a frame, mount or hand-off to the painter.
static inline size_t emeraldMenuText(uint32_t address, uint8_t stop,
                                     uint8_t *_Nullable out, size_t capacity) {
  const GameReadPort *c = gameReadFrame();
  if (!c || !c->advanced || !emeraldIsEN0(c) || !out ||
      !capacity || address < 0x08000000 || address >= 0x09000000)
    return 0;
  unsigned limit = 0x09000000 - address;
  if (limit > capacity)
    limit = (unsigned)capacity;
  return menuTextUntil(c, address, limit, (char *)out, capacity, stop)
             ? strlen((char *)out)
             : 0;
}

#ifdef __OBJC__
#import <Foundation/NSString.h>

// The app and small standalone Swift hosts use the same bridging header.
// End a formatted field at a specific control, or read to end of string.
static inline NSString *_Nonnull emeraldTextUntil(uint32_t address,
                                                  uint8_t stop)
    NS_SWIFT_NAME(cartridgeText(_:until:));
static inline NSString *_Nonnull emeraldTextUntil(uint32_t address,
                                                  uint8_t stop) {
  uint8_t buffer[192];
  if (!emeraldMenuText(address, stop, buffer, sizeof(buffer)))
    return @"";
  return [NSString stringWithUTF8String:(const char *)buffer] ?: @"";
}

static inline NSString *_Nonnull emeraldText(uint32_t address)
    NS_SWIFT_NAME(cartridgeText(_:));
static inline NSString *_Nonnull emeraldText(uint32_t address) {
  return emeraldTextUntil(address, 0xff);
}
#endif
