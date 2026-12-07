#include "xproto.h"

#include "bytes.h"

#include <stdio.h>
#include <string.h>

void xp_handshake(char *out, int max, const uint8_t a[16])
{
   // id = UUID version 4 al azar
   snprintf(out, (size_t)max,
            "{\"type\":\"Handshake\",\"version\":\"messageV1\",\"id\":\"%02x%02x%02x%02x-%02x%02x-4%01x%02x-%01x%01x%02x-"
            "%02x%02x%02x%02x%02x%02x\",\"cv\":\"0\"}",
            a[0], a[1], a[2], a[3], a[4], a[5], a[6] & 15, a[7], 8 | (a[8] & 3), a[8] >> 4, a[9], a[10], a[11],
            a[12], a[13], a[14], a[15]);
}

static int contiene(const uint8_t *d, int n, const char *s)
{
   int l = (int)strlen(s);
   for (int i = 0; i + l <= n; i++) {
      if (memcmp(d + i, s, (size_t)l) == 0) {
         return i;
      }
   }
   return -1;
}

int xp_es_handshake_ack(const uint8_t *d, int n)
{
   return contiene(d, n, "\"HandshakeAck\"") >= 0;
}

int xp_es_desconexion(const uint8_t *d, int n, char *motivo, int max)
{
   if (contiene(d, n, "serverInitiatedDisconnect") < 0) {
      return 0;
   }
   motivo[0] = 0;
   int i = contiene(d, n, "reason");
   if (i >= 0) {
      i += 6;
      while (i < n && (d[i] == '\\' || d[i] == '"' || d[i] == ':' || d[i] == ' ')) {
         i++;
      }
      int k = 0;
      while (i < n && k < max - 1 &&
             ((d[i] >= 'a' && d[i] <= 'z') || (d[i] >= 'A' && d[i] <= 'Z') || (d[i] >= '0' && d[i] <= '9') ||
              d[i] == '_' || d[i] == '-')) {
         motivo[k++] = (char)d[i++];
      }
      motivo[k] = 0;
   }
   return 1;
}

const char *xp_autorizacion(void)
{
   return "{\"message\":\"authorizationRequest\",\"accessKey\":\"4BDB3609-C1F1-4195-9B37-FEFF45DA8B8E\"}";
}

void xp_gamepad_cambio(char *out, int max, int indice, int agregado)
{
   snprintf(out, (size_t)max, "{\"message\":\"gamepadChanged\",\"gamepadIndex\":%d,\"wasAdded\":%s}", indice,
            agregado ? "true" : "false");
}

void xp_resolucion(char *out, int max, const char *alias)
{
   snprintf(out, (size_t)max, "{\"message\":\"userRequestedResolutionUpdate\",\"resolutionAlias\":\"%s\"}", alias);
}

const char *xp_pedir_clave(void)
{
   return "{\"message\":\"videoKeyframeRequested\",\"ifrRequested\":true}";
}

// {"type":"Message","content":"<JSON escapado>","id":"...","target":"...","cv":""}
static void envolver(char *out, int max, const char *destino, const char *contenido, int contador)
{
   char esc[640];
   int k = 0;
   for (const char *c = contenido; *c && k < (int)sizeof(esc) - 2; c++) {
      if (*c == '"' || *c == '\\') {
         esc[k++] = '\\';
      }
      esc[k++] = *c;
   }
   esc[k] = 0;
   snprintf(out, (size_t)max,
            "{\"type\":\"Message\",\"content\":\"%s\",\"id\":\"5c5f2b40-0000-4000-8000-00000000%d\",\"target\":\"%s\","
            "\"cv\":\"\"}",
            esc, 1000 + contador, destino);
}

void xp_mensajes_inicio(int w, int h, int kbps, int fps, char out[XP_MENSAJES_INICIO][768])
{
   char c[512];
   envolver(out[0], 768, "/streaming/systemUi/configuration", "{\"version\":[0,2,0],\"systemUis\":[]}", 0);
   envolver(out[1], 768, "/streaming/properties/clientappinstallidchanged",
            "{\"clientAppInstallId\":\"c97d7ee0-73b2-4239-bf1d-9d805a338429\"}", 1);
   envolver(out[2], 768, "/streaming/characteristics/orientationchanged", "{\"orientation\":0}", 2);
   envolver(out[3], 768, "/streaming/characteristics/touchinputenabledchanged", "{\"touchInputEnabled\":false}", 3);
   snprintf(c, sizeof(c),
            "{\"supportsCustomResolution\":true,\"supportsHevc\":false,\"supportsHdr\":false,\"supportsFps\":%d,"
            "\"maxWidth\":%d,\"maxHeight\":%d,\"maxBitrateKbps\":%d,\"video\":{\"width\":%d,\"height\":%d,"
            "\"maxWidth\":%d,\"maxHeight\":%d,\"maxBitrateKbps\":%d}}",
            fps, w, h, kbps, w, h, w, h, kbps);
   envolver(out[4], 768, "/streaming/characteristics/clientdevicecapabilities", c, 4);
   snprintf(c, sizeof(c),
            "{\"horizontal\":%d,\"vertical\":%d,\"preferredWidth\":%d,\"preferredHeight\":%d,\"safeAreaLeft\":0,"
            "\"safeAreaTop\":0,\"safeAreaRight\":%d,\"safeAreaBottom\":%d,\"supportsCustomResolution\":true}",
            w, h, w, h, w, h);
   envolver(out[5], 768, "/streaming/characteristics/dimensionschanged", c, 5);
}

int xp_metadatos(XpEntrada *e, uint8_t out[16])
{
   wr16le(out, 8);
   wr32le(out + 2, ++e->seq);
   wrdouble_le(out + 6, 0.0);
   out[14] = 0; // puntos de toque
   return 15;
}

int xp_mando(XpEntrada *e, const XpMando *m, double ms, uint8_t out[40])
{
   wr16le(out, 2);
   wr32le(out + 2, ++e->seq);
   wrdouble_le(out + 6, ms);
   out[14] = 1; // un mando
   out[15] = 0; // indice
   wr16le(out + 16, m->botones);
   wr16le(out + 18, (uint16_t)m->lx);
   wr16le(out + 20, (uint16_t)m->ly);
   wr16le(out + 22, (uint16_t)m->rx);
   wr16le(out + 24, (uint16_t)m->ry);
   wr16le(out + 26, m->lt);
   wr16le(out + 28, m->rt);
   wr32le(out + 30, 1); // id de la unidad fisica
   out[34] = 0;
   out[35] = 0;
   out[36] = 0;
   out[37] = 1;
   return 38;
}
