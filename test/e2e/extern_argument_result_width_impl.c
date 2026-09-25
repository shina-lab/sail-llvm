#include <stdint.h>

__int128 zout8(void *state, uint16_t port, uint8_t value) {
  (void)state;
  (void)port;
  (void)value;
  return 0;
}

__int128 zout16(void *state, uint16_t port, uint16_t value) {
  (void)state;
  (void)port;
  (void)value;
  return 0;
}

__int128 zout32(void *state, uint16_t port, uint32_t value) {
  (void)state;
  (void)port;
  (void)value;
  return 0;
}

uint64_t zwiden8(void *state, uint8_t value) {
  (void)state;
  return value;
}

uint8_t znarrow64(void *state, uint64_t value) {
  (void)state;
  return value;
}
