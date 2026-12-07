#include "annexb.h"

#include <stdlib.h>

// Busca el siguiente 00 00 01 desde pos. Devuelve donde empieza el codigo de inicio (un cero
// mas si es 00 00 00 01) y en *payload el primer byte del NAL. Devuelve len si no hay mas.
static uint32_t next_start(const uint8_t *d, uint32_t len, uint32_t pos, uint32_t *payload)
{
   for (uint32_t i = pos; i + 3 <= len; i++) {
      if (d[i + 2] > 1) {
         i += 2; // no puede haber un codigo de inicio que termine antes de i + 3
         continue;
      }
      if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1) {
         *payload = i + 3;
         return (i > pos && d[i - 1] == 0) ? i - 1 : i;
      }
   }
   *payload = len;
   return len;
}

int annexb_split(const uint8_t *data, uint32_t len, AccessUnit **out)
{
   uint32_t cap = 1024, count = 0;
   AccessUnit *list = malloc(cap * sizeof(AccessUnit));
   if (!list) {
      *out = NULL;
      return 0;
   }

   uint32_t payload;
   uint32_t start = next_start(data, len, 0, &payload);
   int open = 0, has_vcl = 0;
   AccessUnit cur = {0};

   while (start < len) {
      uint32_t next_payload;
      uint32_t next = next_start(data, len, payload, &next_payload);
      if (payload >= next) { // NAL vacio
         start = next;
         payload = next_payload;
         continue;
      }

      uint8_t type = data[payload] & 0x1F;
      int vcl = (type == 1 || type == 5);
      // first_mb_in_slice == 0 se codifica como un solo bit 1 (ue(v) de 0)
      int first_slice = vcl && payload + 1 < next && (data[payload + 1] & 0x80);
      int starts_au = type == 9 || type == 7 || type == 8 || type == 6 || (type >= 14 && type <= 18)
                      || first_slice;

      if (open && has_vcl && starts_au) {
         cur.size = start - cur.offset;
         if (count == cap) {
            cap *= 2;
            AccessUnit *bigger = realloc(list, cap * sizeof(AccessUnit));
            if (!bigger) {
               break;
            }
            list = bigger;
         }
         list[count++] = cur;
         open = 0;
      }
      if (!open) {
         cur.offset = start;
         cur.idr = 0;
         cur.sps = 0;
         has_vcl = 0;
         open = 1;
      }
      has_vcl |= vcl;
      cur.idr |= (type == 5);
      cur.sps |= (type == 7);

      start = next;
      payload = next_payload;
   }

   if (open && has_vcl) {
      cur.size = len - cur.offset;
      if (count < cap) {
         list[count++] = cur;
      }
   }

   *out = list;
   return (int)count;
}
