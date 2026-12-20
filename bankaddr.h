#ifndef VCSC_BANKADDR_H
#define VCSC_BANKADDR_H

/* Reserved o26 import spelling for a placement-dependent hardware address.
 * No object provides these symbols: each use resolves in its source bank.
 * __vcsc_bankaddr$[za]$hhhh[$bank$hhhh ...] (default first, then overrides).
 */
#include <stdint.h>
#include <string.h>

#define VCSC_BANKADDR_PREFIX "__vcsc_bankaddr$"
#define VCSC_BANKADDR_MAX 192

static inline int vcsc_is_bankaddr(const char *name) {
   return name && !strncmp(name, VCSC_BANKADDR_PREFIX, sizeof(VCSC_BANKADDR_PREFIX) - 1);
}

static inline const char *vcsc_bankaddr_value(const char *p, uint16_t *value) {
   *value = 0;
   for (int i = 0; i < 4; ++i, ++p) {
      unsigned digit;
      if (*p >= '0' && *p <= '9') digit = (unsigned)(*p - '0');
      else if (*p >= 'A' && *p <= 'F') digit = (unsigned)(*p - 'A') + 10;
      else return NULL;
      *value = (uint16_t)((*value << 4) | digit);
   }
   return *p == '$' || !*p ? p : NULL;
}

static inline const char *vcsc_bankaddr_default(const char *name, int *zp, uint16_t *value) {
   const char *p = name + sizeof(VCSC_BANKADDR_PREFIX) - 1;
   if ((*p != 'z' && *p != 'a') || p[1] != '$') return NULL;
   *zp = *p == 'z';
   return vcsc_bankaddr_value(p + 2, value);
}

static inline const char *vcsc_bankaddr_override(const char *p, const char **bank,
                                                 size_t *len, uint16_t *value) {
   const char *end;
   if (*p != '$') return NULL;
   *bank = p + 1;
   end = strchr(*bank, '$');
   if (!end || end == *bank) return NULL;
   *len = (size_t)(end - *bank);
   return vcsc_bankaddr_value(end + 1, value);
}

#endif
