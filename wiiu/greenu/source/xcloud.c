#include "xcloud.h"

#include "idioma.h"
#include "json.h"
#include "plat_wiiu.h"
#include "red.h"
#include "stream.h"

#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <whb/log.h>

#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

// Aplicacion de Xbox de Microsoft (la misma que usan green-nx y xbox.com) y sus permisos.
#define CLIENT_ID      "1f907974-e22b-4810-a9de-d9647380c97e"
#define SCOPE          "xboxlive.signin openid profile offline_access"
#define URL_CODIGO     "https://login.microsoftonline.com/consumers/oauth2/v2.0/devicecode"
#define URL_TOKEN      "https://login.microsoftonline.com/consumers/oauth2/v2.0/token"
#define URL_XBL        "https://user.auth.xboxlive.com/user/authenticate"
#define URL_XSTS       "https://xsts.auth.xboxlive.com/xsts/authorize"
#define URL_GSSV       "https://xgpuweb.gssv-play-prod.xboxlive.com/v2/login/user"
// El mismo portal para jugar a distancia con una Xbox propia (como green-nx: src/core/auth.cpp)
#define URL_GSSV_CASA  "https://xhome.gssv-play-prod.xboxlive.com/v2/login/user"
#define URL_CATALOGO   "https://displaycatalog.mp.microsoft.com/v7.0/products"
// Permiso para que la consola en la nube entre con esta cuenta (POST /connect), como en green-nx.
#define URL_PASSPORT   "https://login.live.com/oauth20_token.srf"
#define SCOPE_CONSOLA  "service::http://Passport.NET/purpose::PURPOSE_XBOX_CLOUD_CONSOLE_TRANSFER_TOKEN"
#define MERCADO        "MX"

#define CARPETA        "fs:/vol/external01/wiiu/greenu"
#define ARCHIVO_SESION CARPETA "/cuenta.json"

#define T_FORM "application/x-www-form-urlencoded"
#define T_JSON "application/json"

// Lo que el portal cree que es este cliente (igual que el preset 720 de xcloud_restest.py).
#define INFO_DISPOSITIVO                                                                                        \
   "X-MS-Device-Info: {\"appInfo\":{\"env\":{\"clientAppId\":\"www.xbox.com\",\"clientAppType\":\"browser\","  \
   "\"clientAppVersion\":\"26.1.97\",\"clientSdkVersion\":\"10.3.7\",\"httpEnvironment\":\"prod\","             \
   "\"sdkInstallId\":\"\"}},\"dev\":{\"hw\":{\"make\":\"Microsoft\",\"model\":\"unknown\",\"sdktype\":\"web\"},"  \
   "\"os\":{\"name\":\"android\",\"ver\":\"22631.2715\",\"platform\":\"desktop\"},\"displayInfo\":"             \
   "{\"dimensions\":{\"widthInPixels\":1280,\"heightInPixels\":720},\"pixelDensity\":{\"dpiX\":1,\"dpiY\":1}},"  \
   "\"browser\":{\"browserName\":\"chrome\",\"browserVersion\":\"140.0.3485.54\"}}}"

// Versiones de los canales de datos que acepta el cliente (igual que xbox.com/play y green-nx).
#define CONFIG_CANALES                                                                                          \
   "{\"chatConfiguration\":{\"bytesPerSample\":2,\"expectedClipDurationMs\":20,\"format\":{\"codec\":\"opus\","   \
   "\"container\":\"webm\"},\"numChannels\":1,\"sampleFrequencyHz\":24000},\"chat\":{\"minVersion\":1,"          \
   "\"maxVersion\":1},\"control\":{\"minVersion\":1,\"maxVersion\":3},\"input\":{\"minVersion\":1,"               \
   "\"maxVersion\":9},\"message\":{\"minVersion\":1,\"maxVersion\":1},\"reliableinput\":{\"minVersion\":9,"      \
   "\"maxVersion\":9},\"unreliableinput\":{\"minVersion\":9,\"maxVersion\":9}}"

#define PILA (512 * 1024)

enum
{
   PEDIDO_NADA,
   PEDIDO_CONECTAR,
   PEDIDO_CERRAR,
   PEDIDO_JUGAR,
};

static OSThread *sHilo;
static uint8_t *sPila;
static OSMutex sMutex;
static volatile int sPedido;
static volatile int sSalir;
static volatile int sDejar;   // el usuario quiere dejar de jugar (o cancelar mientras se prepara)
static volatile int sEnJuego; // el hilo de red esta en jugar()
static char sPedidoTitulo[48], sPedidoNombre[96]; // con sPedidoCasa, sPedidoTitulo es el serverId de la consola
static volatile int sPedidoCasa;
static XcInfo sInfo; // protegido por sMutex

// Solo los toca el hilo de red. Nunca van al registro.
static char *sRefresh;
static char *sGsToken;
static char sBase[160];
// Juego a distancia (oferta "xhome"): su propio token y region. NULL / "" si la cuenta no tiene consolas.
static char *sGsTokenCasa;
static char sBaseCasa[160];
static int sCasa; // la partida de ahora es con una Xbox propia: gs_pedir usa el portal de xhome

// Lista de juegos y de consolas mientras se arma (hilo de red).
static XcJuego sJuegos[XC_MAX_JUEGOS];
static int sNumJuegos;
static XcConsola sConsolas[XC_MAX_CONSOLAS];
static int sNumConsolas;

uint64_t xc_ahora_ms(void)
{
   return (uint64_t)OSTicksToMilliseconds(OSGetTime());
}

// ---------------------------------------------------------------- estado compartido

static void poner_paso(const char *paso)
{
   OSLockMutex(&sMutex);
   sInfo.estado = XC_TRABAJANDO;
   snprintf(sInfo.paso, sizeof(sInfo.paso), "%s", T(paso));
   sInfo.version++;
   OSUnlockMutex(&sMutex);
   WHBLogPrintf("xcloud: %s", paso);
}

static void poner_error(const char *error, const char *detalle)
{
   OSLockMutex(&sMutex);
   sInfo.estado = XC_ERROR;
   snprintf(sInfo.error, sizeof(sInfo.error), "%s", T(error));
   snprintf(sInfo.detalle, sizeof(sInfo.detalle), "%s", detalle ? T(detalle) : "");
   sInfo.version++;
   OSUnlockMutex(&sMutex);
   WHBLogPrintf("xcloud ERROR: %s | %s", error, detalle ? detalle : "");
}

// Si el portal no dejo entrar (el error ya esta en pantalla), le agrega al detalle como elegir otra region: es lo
// que pasa en los paises donde Xbox Cloud Gaming no esta. Con una region ya elegida, que pruebe otra. soloHttp4xx:
// solo si el portal contesto que no (4xx); si no hubo respuesta, la region no tiene que ver.
static void pista_region(int soloHttp4xx)
{
   const char *pista = T(red_region() == RED_REGION_AUTOMATICA
                            ? "Si vives en un país donde Xbox Cloud Gaming no está disponible, elige una región en "
                              "+ Opciones."
                            : "Prueba otra región en + Opciones (o Automática).");
   OSLockMutex(&sMutex);
   if (sInfo.estado == XC_ERROR && (!soloHttp4xx || strncmp(sInfo.detalle, "HTTP 4", 6) == 0)) {
      size_t n = sizeof(sInfo.detalle), lp = strlen(pista), l = strlen(sInfo.detalle);
      if (l + 1 + lp >= n) {
         // no cabe: se recorta el detalle tecnico (sin partir una letra de UTF-8)
         l = n > lp + 6 ? n - lp - 6 : 0;
         while (l > 0 && ((unsigned char)sInfo.detalle[l] & 0xC0) == 0x80) {
            l--;
         }
         memcpy(sInfo.detalle + l, "...", 4);
         l += 3;
      }
      snprintf(sInfo.detalle + l, n - l, "%s%s", l ? " " : "", pista);
      sInfo.version++;
   }
   OSUnlockMutex(&sMutex);
}

static void poner_codigo(const char *codigo, const char *pagina, uint64_t venceMs)
{
   OSLockMutex(&sMutex);
   sInfo.estado = XC_CODIGO;
   snprintf(sInfo.codigo, sizeof(sInfo.codigo), "%s", codigo);
   snprintf(sInfo.pagina, sizeof(sInfo.pagina), "%s", pagina);
   sInfo.venceMs = venceMs;
   sInfo.version++;
   OSUnlockMutex(&sMutex);
   WHBLogPrintf("xcloud: codigo %s en %s", codigo, pagina);
}

static void poner_cuenta(const char *gamertag, const char *region)
{
   OSLockMutex(&sMutex);
   if (gamertag) {
      snprintf(sInfo.gamertag, sizeof(sInfo.gamertag), "%s", gamertag);
   }
   if (region) {
      snprintf(sInfo.region, sizeof(sInfo.region), "%s", region);
   }
   sInfo.version++;
   OSUnlockMutex(&sMutex);
}

static void poner_listo(void)
{
   OSLockMutex(&sMutex);
   sInfo.estado = XC_LISTO;
   sInfo.numJuegos = sNumJuegos;
   memcpy(sInfo.juegos, sJuegos, sizeof(XcJuego) * (size_t)sNumJuegos);
   sInfo.numConsolas = sNumConsolas;
   memcpy(sInfo.consolas, sConsolas, sizeof(XcConsola) * (size_t)sNumConsolas);
   sInfo.version++;
   OSUnlockMutex(&sMutex);
   WHBLogPrintf("xcloud: listo, %d juegos y %d consolas", sNumJuegos, sNumConsolas);
}

void xc_info(XcInfo *info)
{
   OSLockMutex(&sMutex);
   if (info->version != sInfo.version) {
      memcpy(info, &sInfo, sizeof(*info));
   }
   OSUnlockMutex(&sMutex);
}

// ---------------------------------------------------------------- utilidades

// Espera en pedazos de 100 ms. Devuelve 1 si hay que salir de la app.
static int esperar_ms(uint32_t ms)
{
   while (ms > 0 && !sSalir) {
      uint32_t p = ms > 100 ? 100 : ms;
      OSSleepTicks(OSMillisecondsToTicks(p));
      ms -= p;
   }
   return sSalir;
}

static char *armar(const char *fmt, ...)
{
   va_list ap;
   va_start(ap, fmt);
   int n = vsnprintf(NULL, 0, fmt, ap);
   va_end(ap);
   if (n < 0) {
      return NULL;
   }
   char *s = malloc((size_t)n + 1);
   if (!s) {
      return NULL;
   }
   va_start(ap, fmt);
   vsnprintf(s, (size_t)n + 1, fmt, ap);
   va_end(ap);
   return s;
}

// s como cadena JSON con comillas (malloc).
static char *comillas(const char *s)
{
   size_t n = json_escapar(NULL, 0, s);
   char *d = malloc(n + 1);
   if (d) {
      json_escapar(d, n + 1, s);
   }
   return d;
}

static void sin_saltos(char *s)
{
   for (; *s; s++) {
      if ((unsigned char)*s < 0x20) {
         *s = ' ';
      }
   }
}

// Detalle legible de una respuesta fallida: error/descripcion de Microsoft, XErr de Xbox o el inicio del cuerpo.
static void detalle_de(char *d, size_t n, const RedRespuesta *r)
{
   if (r->estado == 0) {
      snprintf(d, n, T("Sin respuesta del servidor: %s"), r->error);
      return;
   }
   Json *j = json_leer(r->cuerpo);
   const char *err = json_texto(j, "error");
   const char *desc = json_texto(j, "error_description");
   double xerr = json_numero(j, "XErr", 0.0);
   if (err) {
      snprintf(d, n, "HTTP %ld: %s%s%.200s", r->estado, err, desc ? " - " : "", desc ? desc : "");
   } else if (xerr != 0.0) {
      snprintf(d, n, "HTTP %ld: XErr %.0f %s", r->estado, xerr, json_texto(j, "Message") ? json_texto(j, "Message") : "");
   } else {
      snprintf(d, n, "HTTP %ld: %.200s", r->estado, r->cuerpo && r->cuerpo[0] ? r->cuerpo : "(sin cuerpo)");
   }
   json_liberar(j);
   sin_saltos(d);
}

static void fallo(const char *error, const RedRespuesta *r)
{
   char d[320];
   if (r->relojMal) {
      // Los certificados se revisan contra el reloj de la consola: si esta mal, ninguna conexion segura sirve.
      char fecha[64];
      red_fecha_consola(fecha, sizeof(fecha));
      snprintf(d, sizeof(d),
               T("La consola dice que hoy es %s, y con esa fecha los certificados de Microsoft %s. Pon la fecha y "
                 "la hora correctas en Configuración de la consola (Fecha y hora) y presiona A."),
               fecha, T(r->relojMal == 1 ? "todavía no son válidos" : "ya vencieron"));
      poner_error(r->relojMal == 1 ? "La fecha de la consola está atrasada" : "La fecha de la consola está adelantada",
                  d);
      return;
   }
   detalle_de(d, sizeof(d), r);
   poner_error(error, d);
}

// Hace la peticion y lee el JSON. 0 si llego 2xx con JSON; si no, deja el error en pantalla y devuelve -1.
static int pedir_json(const char *que, const char *metodo, const char *url, const char *cuerpo, const char *tipo,
                      const char *const *cabeceras, Json **out)
{
   RedRespuesta r;
   *out = NULL;
   if (red_pedir(metodo, url, cuerpo, tipo, cabeceras, &r) != 0 || r.estado < 200 || r.estado >= 300) {
      if (!sSalir) {
         fallo(que, &r);
      }
      red_liberar(&r);
      return -1;
   }
   *out = json_leer(r.cuerpo);
   if (!*out) {
      char d[320];
      snprintf(d, sizeof(d), T("HTTP %ld, pero la respuesta no es JSON: %.120s"), r.estado, r.cuerpo ? r.cuerpo : "");
      sin_saltos(d);
      poner_error(que, d);
      red_liberar(&r);
      return -1;
   }
   red_liberar(&r);
   return 0;
}

// ---------------------------------------------------------------- sesion guardada en la SD

static char *sesion_leer(void)
{
   FILE *f = fopen(ARCHIVO_SESION, "rb");
   if (!f) {
      return NULL;
   }
   char *buf = malloc(16384);
   size_t n = buf ? fread(buf, 1, 16383, f) : 0;
   fclose(f);
   if (!buf) {
      return NULL;
   }
   buf[n] = 0;
   Json *j = json_leer(buf);
   const char *rt = json_texto(j, "refresh_token");
   char *r = rt && *rt ? strdup(rt) : NULL;
   json_liberar(j);
   free(buf);
   return r;
}

static void sesion_guardar(const char *rt)
{
   mkdir(CARPETA, 0777);
   char *q = comillas(rt);
   FILE *f = fopen(ARCHIVO_SESION, "wb");
   if (f && q) {
      fprintf(f, "{\"refresh_token\":%s}\n", q);
      fclose(f);
   } else {
      if (f) {
         fclose(f);
      }
      WHBLogPrint("xcloud: no se pudo guardar la sesion en la SD");
   }
   free(q);
}

static void sesion_borrar(void)
{
   remove(ARCHIVO_SESION);
   free(sRefresh);
   sRefresh = NULL;
}

static void nuevo_refresh(const char *rt)
{
   if (!rt || !*rt) {
      return;
   }
   free(sRefresh);
   sRefresh = strdup(rt);
   sesion_guardar(sRefresh);
}

// ---------------------------------------------------------------- cuenta de Microsoft

// 0 = listo (*acceso), 1 = la sesion guardada ya no sirve (pedir codigo), -1 = error (ya en pantalla)
static int msa_renovar(char **acceso)
{
   const char *pares[] = {"client_id", CLIENT_ID, "grant_type", "refresh_token", "refresh_token", sRefresh,
                          "scope", SCOPE, NULL};
   char *form = red_formulario(pares);
   RedRespuesta r;
   int ok = red_pedir("POST", URL_TOKEN, form, T_FORM, NULL, &r);
   free(form);
   if (ok != 0) {
      if (!sSalir) {
         fallo("No se pudo conectar con Microsoft", &r);
      }
      red_liberar(&r);
      return -1;
   }
   Json *j = json_leer(r.cuerpo);
   const char *at = json_texto(j, "access_token");
   int res;
   if (r.estado == 200 && at) {
      *acceso = strdup(at);
      nuevo_refresh(json_texto(j, "refresh_token"));
      res = 0;
   } else {
      const char *e = json_texto(j, "error");
      if (e && (strcmp(e, "invalid_grant") == 0 || strcmp(e, "interaction_required") == 0)) {
         WHBLogPrintf("xcloud: la sesion guardada ya no sirve (%s)", e);
         res = 1;
      } else {
         fallo("Microsoft no renovó la sesión", &r);
         res = -1;
      }
   }
   json_liberar(j);
   red_liberar(&r);
   return res;
}

// "https://www.microsoft.com/link" -> "microsoft.com/link"
static void pagina_corta(char *d, size_t n, const char *url)
{
   const char *p = url;
   if (strncmp(p, "https://", 8) == 0) {
      p += 8;
   } else if (strncmp(p, "http://", 7) == 0) {
      p += 7;
   }
   if (strncmp(p, "www.", 4) == 0) {
      p += 4;
   }
   snprintf(d, n, "%s", p);
   size_t l = strlen(d);
   if (l && d[l - 1] == '/') {
      d[l - 1] = 0;
   }
}

// Inicio de sesion con codigo: la pantalla muestra el codigo y aqui se espera a que la persona lo escriba.
// 0 = listo (*acceso), -1 = error (ya en pantalla) o salir.
static int msa_codigo(char **acceso)
{
   for (;;) { // un codigo nuevo cada vez que vence
      poner_paso("Pidiendo un código para iniciar sesión...");
      const char *pares[] = {"client_id", CLIENT_ID, "scope", SCOPE, NULL};
      char *form = red_formulario(pares);
      Json *dc = NULL;
      int ok = pedir_json("No se pudo pedir el código de inicio de sesión", "POST", URL_CODIGO, form, T_FORM, NULL,
                          &dc);
      free(form);
      if (ok != 0) {
         return -1;
      }
      const char *codigo = json_texto(dc, "user_code");
      const char *dispositivo = json_texto(dc, "device_code");
      const char *url = json_texto(dc, "verification_uri");
      if (!codigo || !dispositivo || !url) {
         poner_error("Microsoft no mandó el código", "Falta user_code, device_code o verification_uri");
         json_liberar(dc);
         return -1;
      }
      char pagina[96];
      pagina_corta(pagina, sizeof(pagina), url);
      uint32_t intervalo = (uint32_t)json_numero(dc, "interval", 5.0);
      uint64_t vence = xc_ahora_ms() + (uint64_t)json_numero(dc, "expires_in", 900.0) * 1000u;
      char *disp = strdup(dispositivo);
      poner_codigo(codigo, pagina, vence);
      json_liberar(dc);
      if (intervalo < 1) {
         intervalo = 5;
      }

      int fallosSeguidos = 0;
      for (;;) {
         if (esperar_ms(intervalo * 1000u)) {
            free(disp);
            return -1;
         }
         if (xc_ahora_ms() >= vence) {
            WHBLogPrint("xcloud: el codigo vencio, pidiendo otro");
            break;
         }
         const char *p2[] = {"grant_type", "urn:ietf:params:oauth:grant-type:device_code", "client_id", CLIENT_ID,
                             "device_code", disp, NULL};
         char *f2 = red_formulario(p2);
         RedRespuesta r;
         int ok2 = red_pedir("POST", URL_TOKEN, f2, T_FORM, NULL, &r);
         free(f2);
         if (ok2 != 0) {
            red_liberar(&r);
            if (sSalir) {
               free(disp);
               return -1;
            }
            if (++fallosSeguidos >= 6) { // ~30 s sin red
               fallo("Se perdió la conexión mientras esperaba el código", &r);
               free(disp);
               return -1;
            }
            continue;
         }
         fallosSeguidos = 0;
         Json *t = json_leer(r.cuerpo);
         const char *at = json_texto(t, "access_token");
         if (r.estado == 200 && at) {
            *acceso = strdup(at);
            nuevo_refresh(json_texto(t, "refresh_token"));
            json_liberar(t);
            red_liberar(&r);
            free(disp);
            WHBLogPrint("xcloud: sesion iniciada con codigo");
            return 0;
         }
         const char *e = json_texto(t, "error");
         if (e && strcmp(e, "authorization_pending") == 0) {
            // sigue esperando
         } else if (e && strcmp(e, "slow_down") == 0) {
            intervalo += 5;
         } else if (e && strcmp(e, "expired_token") == 0) {
            json_liberar(t);
            red_liberar(&r);
            break;
         } else if (e && strcmp(e, "authorization_declined") == 0) {
            poner_error("Se canceló el inicio de sesión", "En la página se eligió no dar permiso. Presiona A para "
                                                          "intentar de nuevo.");
            json_liberar(t);
            red_liberar(&r);
            free(disp);
            return -1;
         } else {
            fallo("Microsoft rechazó el inicio de sesión", &r);
            json_liberar(t);
            red_liberar(&r);
            free(disp);
            return -1;
         }
         json_liberar(t);
         red_liberar(&r);
      }
      free(disp);
   }
}

// ---------------------------------------------------------------- Xbox Live y el portal de la nube

static const char *xerr_texto(double xerr)
{
   if (xerr == 2148916233.0) {
      return "Esta cuenta no tiene perfil de Xbox. Entra una vez a xbox.com con ella para crearlo.";
   }
   if (xerr == 2148916235.0) {
      return "Xbox Live no está disponible en el país de esta cuenta.";
   }
   if (xerr == 2148916236.0 || xerr == 2148916237.0) {
      return "La cuenta necesita verificar su edad en xbox.com.";
   }
   if (xerr == 2148916238.0) {
      return "Es una cuenta de menor: un adulto debe agregarla a una familia de Microsoft.";
   }
   return NULL;
}

// XSTS para un "relying party". *token y, si se pide, el gamertag. -1 = error (en pantalla, salvo opcional).
static int xsts(const char *userToken, const char *rp, char **token, char *gamertag, size_t ngt, int opcional)
{
   char *q = comillas(userToken);
   char *rpq = comillas(rp);
   char *cuerpo = armar("{\"Properties\":{\"SandboxId\":\"RETAIL\",\"UserTokens\":[%s]},\"RelyingParty\":%s,"
                        "\"TokenType\":\"JWT\"}",
                        q, rpq);
   free(q);
   free(rpq);
   const char *cab[] = {"x-xbl-contract-version: 1", "Accept: application/json", NULL};
   RedRespuesta r;
   int ok = red_pedir("POST", URL_XSTS, cuerpo, T_JSON, cab, &r);
   free(cuerpo);
   Json *j = ok == 0 ? json_leer(r.cuerpo) : NULL;
   const char *tok = json_texto(j, "Token");
   if (ok != 0 || r.estado != 200 || !tok) {
      if (!opcional && !sSalir) {
         const char *txt = r.estado == 401 ? xerr_texto(json_numero(j, "XErr", 0.0)) : NULL;
         if (txt) {
            char d[320];
            snprintf(d, sizeof(d), "%s (XErr %.0f)", T(txt), json_numero(j, "XErr", 0.0));
            poner_error("Xbox Live no dio permiso a esta cuenta", d);
         } else {
            fallo("Xbox Live no dio permiso a esta cuenta", &r);
         }
      }
      json_liberar(j);
      red_liberar(&r);
      return -1;
   }
   if (token) {
      *token = strdup(tok);
   }
   if (gamertag && ngt) {
      Json *xui = json_elemento(json_ruta(j, "DisplayClaims.xui"), 0);
      const char *gt = json_texto(xui, "gtg");
      snprintf(gamertag, ngt, "%s", gt ? gt : "");
   }
   json_liberar(j);
   red_liberar(&r);
   return 0;
}

// Entra al portal de juego a distancia (xhome) con el mismo permiso que el de la nube. No es un error que falle:
// una cuenta sin Xbox con las funciones remotas activadas no entra, y entonces solo se juega en la nube.
static void portal_casa(const char *tokGssv)
{
   free(sGsTokenCasa);
   sGsTokenCasa = NULL;
   sBaseCasa[0] = 0;
   char *q = comillas(tokGssv);
   char *cuerpo = armar("{\"token\":%s,\"offeringId\":\"xhome\"}", q);
   free(q);
   const char *cab[] = {"x-gssv-client: XboxComBrowser", "Accept: application/json", NULL};
   RedRespuesta r;
   int ok = red_pedir("POST", URL_GSSV_CASA, cuerpo, T_JSON, cab, &r);
   free(cuerpo);
   Json *g = ok == 0 && r.estado == 200 ? json_leer(r.cuerpo) : NULL;
   const char *gs = json_texto(g, "gsToken");
   Json *regiones = json_ruta(g, "offeringSettings.regions");
   const char *base = NULL;
   for (int i = 0; i < json_cuantos(regiones) && !base; i++) {
      Json *reg = json_elemento(regiones, i);
      if (json_verdad(reg, "isDefault")) {
         base = json_texto(reg, "baseUri");
      }
   }
   if (gs && base) {
      sGsTokenCasa = strdup(gs);
      snprintf(sBaseCasa, sizeof(sBaseCasa), "%s", base);
      size_t l = strlen(sBaseCasa);
      while (l && sBaseCasa[l - 1] == '/') {
         sBaseCasa[--l] = 0;
      }
      WHBLogPrintf("xcloud: juego a distancia -> %s", sBaseCasa);
   } else if (ok == 0 && r.estado == 200) {
      // (sin el cuerpo: podria traer el token)
      WHBLogPrint("xcloud: sin juego a distancia (la respuesta no trae gsToken o region por defecto)");
   } else {
      char d[320];
      detalle_de(d, sizeof(d), &r);
      WHBLogPrintf("xcloud: sin juego a distancia (%s)", d);
   }
   json_liberar(g);
   red_liberar(&r);
}

// 0 = listo; -1 = error de la cuenta (en pantalla); -2 = la cuenta entro, pero el portal de la nube no dejo entrar
// (en pantalla, sin sGsToken): si entro al de juego a distancia (sGsTokenCasa), todavia se puede jugar con una Xbox.
static int xbox_y_portal(const char *acceso)
{
   // 1. token de usuario de Xbox Live
   poner_paso("Entrando a Xbox Live...");
   char *ticket = armar("d=%s", acceso);
   char *q = comillas(ticket);
   free(ticket);
   char *cuerpo = armar("{\"Properties\":{\"AuthMethod\":\"RPS\",\"RpsTicket\":%s,\"SiteName\":"
                        "\"user.auth.xboxlive.com\"},\"RelyingParty\":\"http://auth.xboxlive.com\","
                        "\"TokenType\":\"JWT\"}",
                        q);
   free(q);
   const char *cab[] = {"x-xbl-contract-version: 1", "Accept: application/json", NULL};
   Json *u = NULL;
   int ok = pedir_json("No se pudo entrar a Xbox Live", "POST", URL_XBL, cuerpo, T_JSON, cab, &u);
   free(cuerpo);
   if (ok != 0) {
      return -1;
   }
   const char *ut = json_texto(u, "Token");
   if (!ut) {
      poner_error("No se pudo entrar a Xbox Live", "La respuesta no trae Token");
      json_liberar(u);
      return -1;
   }
   char *userToken = strdup(ut);
   json_liberar(u);

   // 2. permiso para el portal de juego en la nube (y el gamertag, para mostrarlo)
   poner_paso("Pidiendo permiso para Xbox Cloud Gaming...");
   char *tokGssv = NULL;
   if (xsts(userToken, "http://gssv.xboxlive.com/", &tokGssv, NULL, 0, 0) != 0) {
      free(userToken);
      return -1;
   }
   char gamertag[48];
   if (xsts(userToken, "http://xboxlive.com", NULL, gamertag, sizeof(gamertag), 1) == 0 && gamertag[0]) {
      poner_cuenta(gamertag, NULL);
   }
   free(userToken);

   // 3. el portal: token de juego y la region que nos toca (y el de juego a distancia, si la cuenta tiene Xbox)
   poner_paso("Conectando con Xbox Cloud Gaming...");
   portal_casa(tokGssv);
   q = comillas(tokGssv);
   free(tokGssv);
   cuerpo = armar("{\"token\":%s,\"offeringId\":\"xgpuweb\"}", q);
   free(q);
   // el token de antes (de otra region, o de antes de cerrar sesion) ya no sirve si este portal no deja entrar
   free(sGsToken);
   sGsToken = NULL;
   sBase[0] = 0;
   const char *cabG[] = {"x-gssv-client: XboxComBrowser", "Accept: application/json", NULL};
   Json *g = NULL;
   ok = pedir_json("Xbox Cloud Gaming no dejó entrar", "POST", URL_GSSV, cuerpo, T_JSON, cabG, &g);
   free(cuerpo);
   if (ok != 0) {
      pista_region(1);
      return -2;
   }
   const char *gs = json_texto(g, "gsToken");
   Json *regiones = json_ruta(g, "offeringSettings.regions");
   Json *elegida = NULL;
   for (int i = 0; i < json_cuantos(regiones); i++) {
      Json *reg = json_elemento(regiones, i);
      if (json_verdad(reg, "isDefault")) {
         elegida = reg;
         break;
      }
   }
   const char *base = json_texto(elegida, "baseUri");
   if (!gs || !base) {
      poner_error("Xbox Cloud Gaming no dejó entrar",
                  !gs ? "La respuesta no trae gsToken"
                      : "Ninguna región por defecto: ¿Xbox Cloud Gaming no está disponible en tu país?");
      pista_region(0);
      json_liberar(g);
      return -2;
   }
   sGsToken = strdup(gs);
   snprintf(sBase, sizeof(sBase), "%s", base);
   size_t l = strlen(sBase);
   while (l && sBase[l - 1] == '/') {
      sBase[--l] = 0;
   }
   const char *nombreRegion = json_texto(elegida, "name");
   poner_cuenta(NULL, nombreRegion ? nombreRegion : "");
   WHBLogPrintf("xcloud: region %s -> %s", nombreRegion ? nombreRegion : "?", sBase);
   json_liberar(g);
   return 0;
}

// ---------------------------------------------------------------- catalogo

// La mejor imagen para la caratula: el poster (2:3, como la caja de un juego) y si no hay, la de la caja (1:1).
static const char *elegir_imagen(Json *imagenes)
{
   static const char *preferidas[] = {"Poster", "BoxArt", "FeaturePromotionalSquareArt", "Tile"};
   for (unsigned p = 0; p < sizeof(preferidas) / sizeof(preferidas[0]); p++) {
      for (int i = 0; i < json_cuantos(imagenes); i++) {
         Json *im = json_elemento(imagenes, i);
         const char *uso = json_texto(im, "ImagePurpose");
         const char *uri = json_texto(im, "Uri");
         if (uso && uri && strcasecmp(uso, preferidas[p]) == 0) {
            return uri;
         }
      }
   }
   return NULL;
}

static int por_nombre(const void *a, const void *b)
{
   return strcasecmp(((const XcJuego *)a)->nombre, ((const XcJuego *)b)->nombre);
}

static void poner_nombres(void)
{
   for (int i = 0; i < sNumJuegos; i += 20) {
      char ids[20 * 24 + 1];
      ids[0] = 0;
      for (int k = i; k < sNumJuegos && k < i + 20; k++) {
         if (!sJuegos[k].productId[0]) {
            continue;
         }
         if (ids[0]) {
            strcat(ids, ",");
         }
         strcat(ids, sJuegos[k].productId);
      }
      if (!ids[0]) {
         continue;
      }
      char *url = armar("%s?bigIds=%s&market=" MERCADO "&languages=%s&fieldsTemplate=Details", URL_CATALOGO,
                        ids, idioma_locale());
      RedRespuesta r;
      int ok = red_pedir("GET", url, NULL, NULL, NULL, &r);
      free(url);
      if (ok != 0 || r.estado != 200) {
         WHBLogPrintf("xcloud: nombres: HTTP %ld %s", r.estado, r.error);
         red_liberar(&r);
         continue; // se quedan con su productId
      }
      Json *c = json_leer(r.cuerpo);
      red_liberar(&r);
      Json *productos = json_campo(c, "Products");
      for (int p = 0; p < json_cuantos(productos); p++) {
         Json *prod = json_elemento(productos, p);
         const char *pid = json_texto(prod, "ProductId");
         Json *loc = json_elemento(json_campo(prod, "LocalizedProperties"), 0);
         const char *titulo = json_texto(loc, "ProductTitle");
         const char *imagen = elegir_imagen(json_campo(loc, "Images"));
         if (!pid || !titulo) {
            continue;
         }
         for (int k = 0; k < sNumJuegos; k++) {
            if (strcasecmp(sJuegos[k].productId, pid) == 0) {
               snprintf(sJuegos[k].nombre, sizeof(sJuegos[k].nombre), "%s", titulo);
               if (imagen && strlen(imagen) < sizeof(sJuegos[k].imagen)) {
                  snprintf(sJuegos[k].imagen, sizeof(sJuegos[k].imagen), "%s", imagen);
               }
            }
         }
      }
      json_liberar(c);
   }
}

static int cargar_catalogo(void)
{
   poner_paso("Buscando tus juegos...");
   char *aut = armar("Authorization: Bearer %s", sGsToken);
   char *url = armar("%s/v2/titles", sBase);
   const char *cab[] = {"Accept: application/json", "X-Gssv-Client: XboxComBrowser", INFO_DISPOSITIVO, aut, NULL};
   Json *t = NULL;
   int ok = pedir_json("No se pudo leer la lista de juegos", "GET", url, NULL, NULL, cab, &t);
   free(url);
   free(aut);
   if (ok != 0) {
      return -1;
   }
   Json *res = json_campo(t, "results");
   int total = json_cuantos(res);
   sNumJuegos = 0;
   for (int i = 0; i < total && sNumJuegos < XC_MAX_JUEGOS; i++) {
      Json *it = json_elemento(res, i);
      Json *det = json_campo(it, "details");
      const char *tid = json_texto(it, "titleId");
      if (!tid || !json_verdad(det, "hasEntitlement")) {
         continue; // solo los que esta cuenta puede jugar
      }
      XcJuego *jg = &sJuegos[sNumJuegos++];
      memset(jg, 0, sizeof(*jg));
      snprintf(jg->titleId, sizeof(jg->titleId), "%s", tid);
      const char *pid = json_texto(det, "productId");
      snprintf(jg->productId, sizeof(jg->productId), "%s", pid ? pid : "");
      snprintf(jg->nombre, sizeof(jg->nombre), "%s", pid && *pid ? pid : tid);
   }
   json_liberar(t);
   WHBLogPrintf("xcloud: %d titulos en la nube, %d jugables con esta cuenta", total, sNumJuegos);
   if (sNumJuegos > 0) {
      poner_paso("Leyendo los nombres de tus juegos...");
      poner_nombres();
      qsort(sJuegos, (size_t)sNumJuegos, sizeof(XcJuego), por_nombre);
      int conImagen = 0;
      const char *ejemplo = "-";
      for (int k = 0; k < sNumJuegos; k++) {
         if (sJuegos[k].imagen[0]) {
            ejemplo = conImagen++ ? ejemplo : sJuegos[k].imagen;
         }
      }
      WHBLogPrintf("xcloud: %d de %d con caratula (nombres en %s; por ejemplo %.100s)", conImagen, sNumJuegos,
                   idioma_locale(), ejemplo);
   }
   return 0;
}

// ---------------------------------------------------------------- consolas (juego a distancia)

// Las Xbox de la cuenta con las funciones remotas activadas (GET /v6/servers/home, como green-nx:
// src/core/catalog.cpp). No es un error que falle: la lista queda vacia y solo se ve la nube.
static void cargar_consolas(void)
{
   sNumConsolas = 0;
   if (!sGsTokenCasa || !sBaseCasa[0]) {
      return;
   }
   poner_paso("Buscando tus consolas...");
   char *aut = armar("Authorization: Bearer %s", sGsTokenCasa);
   char *url = armar("%s/v6/servers/home", sBaseCasa);
   const char *cab[] = {"Accept: application/json", "X-Gssv-Client: XboxComBrowser", INFO_DISPOSITIVO, aut, NULL};
   RedRespuesta r;
   int ok = red_pedir("GET", url, NULL, NULL, cab, &r);
   free(url);
   free(aut);
   if (ok != 0 || r.estado != 200) {
      char d[320];
      detalle_de(d, sizeof(d), &r);
      WHBLogPrintf("xcloud: no se pudo leer la lista de consolas (%s)", d);
      red_liberar(&r);
      return;
   }
   Json *j = json_leer(r.cuerpo);
   red_liberar(&r);
   Json *res = json_campo(j, "results");
   for (int i = 0; i < json_cuantos(res) && sNumConsolas < XC_MAX_CONSOLAS; i++) {
      Json *it = json_elemento(res, i);
      const char *id = json_texto(it, "serverId");
      if (!id || !*id) {
         continue;
      }
      // el nombre viene como deviceName (xbox.com); green-nx lo lee como serverName
      const char *nombre = json_texto(it, "deviceName");
      if (!nombre || !*nombre) {
         nombre = json_texto(it, "serverName");
      }
      const char *tipo = json_texto(it, "consoleType");
      const char *estado = json_texto(it, "powerState");
      XcConsola *c = &sConsolas[sNumConsolas++];
      memset(c, 0, sizeof(*c));
      snprintf(c->serverId, sizeof(c->serverId), "%s", id);
      snprintf(c->nombre, sizeof(c->nombre), "%s", nombre ? nombre : "");
      snprintf(c->tipo, sizeof(c->tipo), "%s", tipo ? tipo : "");
      snprintf(c->estado, sizeof(c->estado), "%s", estado ? estado : "");
      WHBLogPrintf("xcloud: consola \"%s\" [%s] %s", c->nombre, c->tipo, c->estado);
   }
   WHBLogPrintf("xcloud: %d consolas para jugar a distancia", sNumConsolas);
   json_liberar(j);
}

// ---------------------------------------------------------------- el trabajo completo

static void conectar(void)
{
   OSLockMutex(&sMutex);
   sInfo.numJuegos = sInfo.numConsolas = 0;
   sInfo.gamertag[0] = sInfo.region[0] = sInfo.error[0] = sInfo.detalle[0] = sInfo.nube[0] = 0;
   sInfo.version++;
   OSUnlockMutex(&sMutex);
   sNumJuegos = sNumConsolas = 0;

   char *acceso = NULL;
   if (!sRefresh) {
      sRefresh = sesion_leer();
   }
   if (sRefresh) {
      poner_paso("Renovando tu sesión...");
      int r = msa_renovar(&acceso);
      if (r < 0) {
         return;
      }
      if (r == 1) {
         sesion_borrar();
      }
   }
   if (!acceso && msa_codigo(&acceso) != 0) {
      return;
   }
   int ok = xbox_y_portal(acceso);
   free(acceso);
   if (ok == -2 && sGsTokenCasa) {
      // La nube no dejo entrar (pasa en los paises donde Xbox Cloud Gaming no esta), pero el juego a distancia no
      // depende del pais: si la cuenta tiene una Xbox, se sigue sin juegos en la nube y con el motivo a la vista.
      // El error ya se puso en pantalla; se guarda por si no hay consolas.
      char error[128], detalle[320];
      OSLockMutex(&sMutex);
      snprintf(error, sizeof(error), "%s", sInfo.error);
      snprintf(detalle, sizeof(detalle), "%s", sInfo.detalle);
      OSUnlockMutex(&sMutex);
      WHBLogPrint("xcloud: sin la nube; se buscan las consolas para jugar a distancia");
      cargar_consolas();
      if (sNumConsolas == 0) {
         poner_error(error, detalle);
         return;
      }
      OSLockMutex(&sMutex);
      snprintf(sInfo.nube, sizeof(sInfo.nube), "%s: %s", error, detalle);
      OSUnlockMutex(&sMutex);
      poner_listo();
      return;
   }
   if (ok != 0 || cargar_catalogo() != 0) {
      return;
   }
   cargar_consolas();
   poner_listo();
}

// ---------------------------------------------------------------- jugar (sesion en la nube + transmision)

static void juego_paso(const char *paso)
{
   OSLockMutex(&sMutex);
   sInfo.estado = XC_PREPARANDO;
   snprintf(sInfo.paso, sizeof(sInfo.paso), "%s", T(paso));
   sInfo.version++;
   OSUnlockMutex(&sMutex);
   WHBLogPrintf("juego: %s", paso);
}

static void juego_estado(XcEstado e)
{
   OSLockMutex(&sMutex);
   sInfo.estado = e;
   sInfo.version++;
   OSUnlockMutex(&sMutex);
}

static void juego_fin(const char *error, const char *detalle)
{
   OSLockMutex(&sMutex);
   sInfo.estado = XC_FIN_JUEGO;
   snprintf(sInfo.error, sizeof(sInfo.error), "%s", T(error));
   snprintf(sInfo.detalle, sizeof(sInfo.detalle), "%s", detalle ? T(detalle) : "");
   sInfo.version++;
   OSUnlockMutex(&sMutex);
   WHBLogPrintf("juego: FIN: %s | %s", error, detalle ? detalle : "");
}

static int dejar(void)
{
   return sSalir || sDejar;
}

// Espera en pedazos de 50 ms. Devuelve 1 si hay que dejar de jugar.
static int esperar_juego(uint32_t ms)
{
   while (ms > 0 && !dejar()) {
      uint32_t p = ms > 50 ? 50 : ms;
      OSSleepTicks(OSMillisecondsToTicks(p));
      ms -= p;
   }
   return dejar();
}

// Peticion al portal de la region (sBase + ruta) con el token de juego; en una partida con una Xbox propia, al de
// juego a distancia.
static int gs_pedir(const char *metodo, const char *ruta, const char *cuerpo, RedRespuesta *r)
{
   const char *tok = sCasa ? sGsTokenCasa : sGsToken;
   char *url = armar("%s%s", sCasa ? sBaseCasa : sBase, ruta);
   char *aut = armar("Authorization: Bearer %s", tok ? tok : "");
   const char *cab[] = {"Accept: application/json", "X-Gssv-Client: XboxComBrowser", INFO_DISPOSITIVO, aut, NULL};
   int ok = red_pedir(metodo, url, cuerpo, T_JSON, cab, r);
   free(url);
   free(aut);
   return ok;
}

static void gs_fallo(const char *que, const RedRespuesta *r)
{
   char d[320];
   detalle_de(d, sizeof(d), r);
   juego_fin(que, d);
}

// Si una partida anterior se corto (la app se cerro de golpe), su sesion sigue ocupando el lugar de la cuenta.
static void borrar_sesiones_viejas(void)
{
   RedRespuesta r;
   if (gs_pedir("GET", sCasa ? "/v5/sessions/home/active" : "/v5/sessions/cloud/active", NULL, &r) == 0 &&
       r.estado == 200 && r.cuerpo) {
      Json *j = json_leer(r.cuerpo);
      Json *lista = (j && j->tipo == JSON_LISTA) ? j : json_campo(j, "results");
      for (int i = 0; i < json_cuantos(lista); i++) {
         Json *s = json_elemento(lista, i);
         const char *p = json_texto(s, "sessionPath");
         if (!p) {
            p = json_texto(s, "path");
         }
         if (p && *p) {
            char ruta[256];
            snprintf(ruta, sizeof(ruta), "/%s", p + (p[0] == '/'));
            RedRespuesta d;
            gs_pedir("DELETE", ruta, NULL, &d);
            WHBLogPrintf("juego: sesion vieja %s borrada (HTTP %ld)", ruta, d.estado);
            red_liberar(&d);
         }
      }
      json_liberar(j);
   }
   red_liberar(&r);
}

// Token para que la consola en la nube entre con esta cuenta. NULL si fallo (ya en pantalla).
static char *token_consola(void)
{
   if (!sRefresh) {
      juego_fin("Falta la sesión de Microsoft", "Cierra sesión en Opciones (+) y vuelve a entrar.");
      return NULL;
   }
   const char *pares[] = {"client_id", CLIENT_ID, "scope", SCOPE_CONSOLA, "grant_type", "refresh_token",
                          "refresh_token", sRefresh, NULL};
   char *form = red_formulario(pares);
   RedRespuesta r;
   int ok = red_pedir("POST", URL_PASSPORT, form, T_FORM, NULL, &r);
   free(form);
   Json *j = ok == 0 ? json_leer(r.cuerpo) : NULL;
   const char *at = json_texto(j, "access_token");
   char *tok = NULL;
   if (ok == 0 && r.estado == 200 && at) {
      tok = strdup(at);
      nuevo_refresh(json_texto(j, "refresh_token"));
   } else if (!dejar()) {
      gs_fallo("Microsoft no dio permiso para conectar la consola", &r);
   }
   json_liberar(j);
   red_liberar(&r);
   return tok;
}

// Vuelve a pedir los tokens de Xbox (el de juego vence a las pocas horas). 0 si funciono.
static int renovar_portal(void)
{
   char *acceso = NULL;
   if (!sRefresh || msa_renovar(&acceso) != 0) {
      free(acceso);
      return -1;
   }
   int ok = xbox_y_portal(acceso);
   free(acceso);
   if (ok == -2 && sCasa && sGsTokenCasa) {
      return 0; // la nube no dejo entrar, pero esta partida es con una Xbox propia
   }
   return ok;
}

// Texto de errorDetails ({"code":..,"message":..}) si trae algo.
static int detalle_error(const Json *obj, char *d, size_t n)
{
   Json *ed = json_campo(obj, "errorDetails");
   const char *code = json_texto(ed, "code");
   const char *msg = json_texto(ed, "message");
   if ((!code || !*code) && (!msg || !*msg)) {
      return 0;
   }
   snprintf(d, n, "%s%s%s", code ? code : "", code && msg ? ": " : "", msg ? msg : "");
   sin_saltos(d);
   return 1;
}

// La respuesta de GET /sdp y GET /ice trae el contenido como texto JSON dentro de "exchangeResponse".
static Json *intercambio(const char *cuerpo)
{
   Json *j = json_leer(cuerpo);
   const char *ex = json_texto(j, "exchangeResponse");
   if (!ex) {
      return j;
   }
   Json *e = json_leer(ex);
   json_liberar(j);
   return e;
}

// La Xbox propia todavia no puede transmitir: AgentCommandError mientras arranca su servicio de streaming (al
// despertarla, la primera peticion es la que la despierta) y WaitingForServerToRegister mientras ese servicio se
// registra con Microsoft. Las dos se arreglan pidiendo otra vez (como green-nx: src/switch/stream/engine.cpp).
static char sNoLista[320];

// Pide la consola (en la nube, o la Xbox propia con sCasa) y la espera. 0 = lista (Provisioned), -1 = fallo (en
// pantalla) o se dejo, 1 = la Xbox propia todavia no estaba lista (en sNoLista, sin poner en pantalla).
static int sesion_preparar(char *sp, size_t nsp)
{
   juego_paso("Cerrando partidas anteriores...");
   borrar_sesiones_viejas();
   if (dejar()) {
      return -1;
   }

   const char *pidiendo = sCasa ? "Conectando con tu Xbox..." : "Pidiendo una consola en la nube...";
   const char *rutaPlay = sCasa ? "/v5/sessions/home/play" : "/v5/sessions/cloud/play";
   juego_paso(pidiendo);
   // En la nube se pide un juego (titleId); con una Xbox propia, la consola (serverId), y se juega a lo que tenga
   // abierto. Los demas campos son iguales: useIceConnection en true hace que la Xbox rechace la sesion.
   char *t = comillas(sPedidoTitulo);
   char *cuerpo = armar("{\"clientSessionId\":\"\",\"titleId\":%s,\"systemUpdateGroup\":\"\",\"settings\":{"
                        "\"nanoVersion\":\"V3;WebrtcTransport.dll\",\"enableOptionalDataCollection\":false,"
                        "\"enableTextToSpeech\":false,\"highContrast\":0,\"locale\":\"%s\","
                        "\"useIceConnection\":false,\"timezoneOffsetMinutes\":-360,\"sdkType\":\"web\","
                        "\"osName\":\"android\"},\"serverId\":%s,\"fallbackRegionNames\":[]}",
                        sCasa ? "\"\"" : t, idioma_locale(), sCasa ? t : "\"\"");
   free(t);
   RedRespuesta r;
   int ok = gs_pedir("POST", rutaPlay, cuerpo, &r);
   if (ok == 0 && r.estado == 401 && !dejar()) {
      WHBLogPrint("juego: el token de juego vencio; pidiendo otro");
      red_liberar(&r);
      if (renovar_portal() != 0) {
         free(cuerpo);
         return -1; // el error de la cuenta ya esta en pantalla
      }
      juego_paso(pidiendo);
      ok = gs_pedir("POST", rutaPlay, cuerpo, &r);
   }
   free(cuerpo);
   Json *j = ok == 0 ? json_leer(r.cuerpo) : NULL;
   const char *ruta = json_texto(j, "sessionPath");
   if (ok != 0 || r.estado < 200 || r.estado >= 300 || !ruta) {
      if (!dejar()) {
         gs_fallo(sCasa ? "Tu Xbox no aceptó la conexión" : "Xbox no dio una consola para este juego", &r);
      }
      json_liberar(j);
      red_liberar(&r);
      return -1;
   }
   snprintf(sp, nsp, "/%s", ruta + (ruta[0] == '/'));
   json_liberar(j);
   red_liberar(&r);
   WHBLogPrintf("juego: sesion %s", sp);

   char ruta2[300], ultimo[48] = "";
   snprintf(ruta2, sizeof(ruta2), "%s/state", sp);
   uint64_t t0 = xc_ahora_ms();
   int conectado = 0, fallos = 0;
   while (!dejar()) {
      ok = gs_pedir("GET", ruta2, NULL, &r);
      if (ok != 0 || r.estado != 200) {
         if (dejar()) {
            red_liberar(&r);
            return -1;
         }
         if (++fallos >= 5) {
            gs_fallo("Se perdió la conexión con Xbox", &r);
            red_liberar(&r);
            return -1;
         }
         red_liberar(&r);
         esperar_juego(1000);
         continue;
      }
      fallos = 0;
      j = json_leer(r.cuerpo);
      red_liberar(&r);
      const char *st = json_texto(j, "state");
      st = st ? st : "?";
      if (strcmp(st, ultimo) != 0) {
         WHBLogPrintf("juego: estado %s (%.0f s)", st, (double)(xc_ahora_ms() - t0) / 1000.0);
         snprintf(ultimo, sizeof(ultimo), "%s", st);
      }
      uint32_t seg = (uint32_t)((xc_ahora_ms() - t0) / 1000);
      char paso[96];
      if (strcmp(st, "Provisioned") == 0) {
         json_liberar(j);
         return 0;
      } else if (strcmp(st, "Failed") == 0 || strcmp(st, "Error") == 0) {
         char d[320];
         if (!detalle_error(j, d, sizeof(d))) {
            snprintf(d, sizeof(d), T("La sesión quedó en estado %s."), st);
         }
         json_liberar(j);
         if (sCasa && (strstr(d, "AgentCommandError") || strstr(d, "WaitingForServerToRegister"))) {
            snprintf(sNoLista, sizeof(sNoLista), "%s", d);
            return 1;
         }
         juego_fin(sCasa ? "Tu Xbox no pudo empezar la transmisión" : "Xbox no pudo preparar el juego", d);
         return -1;
      } else if (strcmp(st, "ReadyToConnect") == 0) {
         snprintf(paso, sizeof(paso), "%s", T("Conectando tu cuenta a la consola..."));
         if (!conectado) {
            juego_paso(paso);
            char *tok = token_consola();
            if (!tok) {
               json_liberar(j);
               return -1;
            }
            char *q = comillas(tok);
            free(tok);
            char *c2 = armar("{\"userToken\":%s}", q);
            free(q);
            char ruta3[300];
            snprintf(ruta3, sizeof(ruta3), "%s/connect", sp);
            ok = gs_pedir("POST", ruta3, c2, &r);
            free(c2);
            if (ok != 0 || r.estado < 200 || r.estado >= 300) {
               if (!dejar()) {
                  gs_fallo(sCasa ? "Tu Xbox no aceptó la cuenta" : "La consola en la nube no aceptó la cuenta", &r);
               }
               red_liberar(&r);
               json_liberar(j);
               return -1;
            }
            red_liberar(&r);
            conectado = 1;
         }
      } else if (strcmp(st, "WaitingForResources") == 0) {
         snprintf(paso, sizeof(paso), T("Esperando una consola libre... (%u:%02u)"), seg / 60, seg % 60);
      } else if (strcmp(st, "Provisioning") == 0) {
         snprintf(paso, sizeof(paso),
                  T(sCasa ? "Preparando tu Xbox... (%u:%02u)" : "Encendiendo la consola en la nube... (%u:%02u)"),
                  seg / 60, seg % 60);
      } else {
         snprintf(paso, sizeof(paso), T("Preparando el juego (%s)... (%u:%02u)"), st, seg / 60, seg % 60);
      }
      json_liberar(j);
      juego_paso(paso);
      if (seg > 600) {
         juego_fin(sCasa ? "Tu Xbox no estuvo lista" : "La consola en la nube no estuvo lista",
                   "Se esperaron 10 minutos. Intenta otra vez más tarde.");
         return -1;
      }
      esperar_juego(strcmp(st, "WaitingForResources") == 0 ? 1500 : 800);
   }
   return -1;
}

// Oferta SDP, respuesta, candidatos ICE y arranque de la transmision. 0 = arranco.
static int conectar_video(const char *sp)
{
   static char sdp[16384];
   juego_paso("Preparando la conexión de video...");
   if (stream_crear(sdp, sizeof(sdp)) != 0) {
      juego_fin("No se pudo preparar la conexión de video", "No se pudo abrir el puerto UDP de la consola.");
      return -1;
   }
   if (sCasa) {
      // La Xbox propia es mas estricta que la nube: H.264 nivel 3.2 (42e020) en vez de 3.1, como green-nx (que
      // copia a green-vita). Mismo largo: el resto de la oferta no cambia.
      char *nivel = strstr(sdp, "profile-level-id=42e01f");
      if (nivel) {
         memcpy(nivel + 17, "42e020", 6);
      }
   }
   char ruta[300];
   snprintf(ruta, sizeof(ruta), "%s/sdp", sp);
   char *q = comillas(sdp);
   char *cuerpo = armar("{\"messageType\":\"offer\",\"sdp\":%s,\"requestId\":\"1\",\"configuration\":" CONFIG_CANALES
                        "}",
                        q);
   free(q);
   RedRespuesta r;
   int ok = gs_pedir("POST", ruta, cuerpo, &r);
   free(cuerpo);
   if (ok != 0 || r.estado < 200 || r.estado >= 300) {
      if (!dejar()) {
         gs_fallo("Xbox no aceptó la conexión de video", &r);
      }
      red_liberar(&r);
      return -1;
   }
   red_liberar(&r);

   juego_paso("Esperando la respuesta de la consola...");
   char *respuesta = NULL;
   for (int i = 0; i < 120 && !respuesta && !dejar(); i++) {
      ok = gs_pedir("GET", ruta, NULL, &r);
      if (ok == 0 && r.estado == 200 && r.cuerpo && r.cuerpo[0]) {
         Json *ex = intercambio(r.cuerpo);
         char d[320];
         if (detalle_error(ex, d, sizeof(d))) {
            juego_fin("La consola rechazó la conexión de video", d);
            json_liberar(ex);
            red_liberar(&r);
            return -1;
         }
         const char *s = json_texto(ex, "sdp");
         if (s) {
            respuesta = strdup(s);
         }
         json_liberar(ex);
      }
      red_liberar(&r);
      if (!respuesta) {
         esperar_juego(500);
      }
   }
   if (!respuesta) {
      if (!dejar()) {
         juego_fin("La consola no contestó", "No llegó la respuesta SDP en 60 s.");
      }
      return -1;
   }
   ok = stream_respuesta(respuesta);
   free(respuesta);
   if (ok != 0) {
      juego_fin("La respuesta de la consola no sirve", "La respuesta SDP no trae lo necesario (ver el registro).");
      return -1;
   }

   // candidatos ICE: los nuestros (cada uno como texto JSON dentro de la lista) y los del servidor
   juego_paso("Buscando el camino hasta la consola...");
   char lineas[4][160];
   int n = stream_candidatos(lineas, 4);
   const char *uf = stream_ufrag();
   char lista[2048];
   int k = snprintf(lista, sizeof(lista), "{\"messageType\":\"iceCandidate\",\"candidate\":[");
   for (int i = 0; i <= n && k < (int)sizeof(lista); i++) {
      char interno[400];
      snprintf(interno, sizeof(interno),
               "{\"candidate\":\"%.159s\",\"sdpMid\":\"0\",\"sdpMLineIndex\":0,\"usernameFragment\":\"%.32s\"}",
               i < n ? lineas[i] : "a=end-of-candidates", uf);
      char *c = comillas(interno);
      k += snprintf(lista + k, sizeof(lista) - (size_t)k, "%s%s", i ? "," : "", c ? c : "\"\"");
      free(c);
      if (i < n) {
         WHBLogPrintf("juego: candidato local %s", lineas[i]);
      }
   }
   snprintf(lista + k, sizeof(lista) - (size_t)k, "]}");
   snprintf(ruta, sizeof(ruta), "%s/ice", sp);
   ok = gs_pedir("POST", ruta, lista, &r);
   if (ok != 0 || r.estado < 200 || r.estado >= 300) {
      if (!dejar()) {
         gs_fallo("Xbox no aceptó los candidatos ICE", &r);
      }
      red_liberar(&r);
      return -1;
   }
   red_liberar(&r);
   for (int i = 0; i < 60 && stream_num_remotos() == 0 && !dejar(); i++) {
      ok = gs_pedir("GET", ruta, NULL, &r);
      if (ok == 0 && r.estado == 200 && r.cuerpo && r.cuerpo[0]) {
         Json *ex = intercambio(r.cuerpo);
         Json *cands = (ex && ex->tipo == JSON_LISTA) ? ex : json_campo(ex, "candidates");
         for (int c = 0; c < json_cuantos(cands); c++) {
            Json *el = json_elemento(cands, c);
            if (el && el->tipo == JSON_TEXTO) {
               Json *in = json_leer(el->texto);
               const char *linea = in ? json_texto(in, "candidate") : el->texto;
               if (linea) {
                  stream_candidato(linea);
               }
               json_liberar(in);
            } else {
               const char *linea = json_texto(el, "candidate");
               if (linea) {
                  stream_candidato(linea);
               }
            }
         }
         json_liberar(ex);
      }
      red_liberar(&r);
      if (stream_num_remotos() == 0) {
         esperar_juego(300);
      }
   }
   if (stream_num_remotos() == 0) {
      if (!dejar()) {
         juego_fin("La consola no mandó por dónde conectarse", "No llegaron candidatos ICE del servidor.");
      }
      return -1;
   }
   if (stream_arrancar() != 0) {
      juego_fin("No se pudo empezar la transmisión", "No se pudo crear el hilo de la conexión.");
      return -1;
   }
   return 0;
}

// Pide la sesion; con una Xbox propia, varias veces si todavia no esta lista (se esta despertando o registrando,
// lo que puede pasar de un minuto). 0 = lista, -1 = fallo (en pantalla) o se dejo.
static int sesion_con_reintentos(char *sp, size_t nsp)
{
   const int intentos = sCasa ? 6 : 1;
   for (int intento = 1;; intento++) {
      int r = sesion_preparar(sp, nsp);
      if (r != 1) {
         return r;
      }
      WHBLogPrintf("juego: la Xbox no estaba lista (intento %d de %d): %s", intento, intentos, sNoLista);
      if (sp[0]) {
         RedRespuesta d;
         gs_pedir("DELETE", sp, NULL, &d);
         red_liberar(&d);
         sp[0] = 0;
      }
      if (intento >= intentos) {
         char d[480];
         snprintf(d, sizeof(d), "%s (%s)",
                  T("Apaga y vuelve a encender las funciones remotas de la Xbox (Configuración > Dispositivos y "
                    "conexiones > Funciones remotas), o reiníciala, e intenta otra vez."),
                  sNoLista);
         juego_fin("Tu Xbox no terminó de prepararse para jugar a distancia", d);
         return -1;
      }
      char paso[96];
      snprintf(paso, sizeof(paso),
               T(strstr(sNoLista, "WaitingForServerToRegister") ? "Tu Xbox se está registrando... (intento %d de %d)"
                                                                 : "Despertando tu Xbox... (intento %d de %d)"),
               intento + 1, intentos);
      juego_paso(paso);
      if (esperar_juego(5000)) {
         return -1;
      }
   }
}

static void jugar(void)
{
   sEnJuego = 1;
   sCasa = sPedidoCasa;
   char sp[256] = "";
   int fallo = 0;
   WHBLogPrintf("juego: %s (%s %s)", sPedidoNombre, sCasa ? "consola" : "titleId", sPedidoTitulo);
   if (!sCasa && (!sGsToken || !sBase[0])) {
      juego_fin("No hay sesión de Xbox", "Presiona A para volver y actualiza la lista en Opciones (+).");
      sEnJuego = 0;
      return;
   }
   if (sCasa && (!sGsTokenCasa || !sBaseCasa[0])) {
      juego_fin("No se pudo entrar al juego a distancia",
                "Revisa que la Xbox esté encendida o en reposo, con las funciones remotas activadas, y actualiza la "
                "lista en Opciones (+).");
      sEnJuego = 0;
      return;
   }
   if (sesion_con_reintentos(sp, sizeof(sp)) != 0 || conectar_video(sp) != 0) {
      fallo = !dejar();
   } else {
      juego_paso("Conectando el video...");
      char ruta[300];
      snprintf(ruta, sizeof(ruta), "%s/keepalive", sp);
      uint64_t ultimoKeepalive = xc_ahora_ms();
      int jugando = 0;
      while (!dejar()) {
         char motivo[160];
         StEstado e = stream_estado(motivo, sizeof(motivo));
         if (e == ST_JUGANDO && !jugando) {
            jugando = 1;
            juego_estado(XC_JUGANDO);
            WHBLogPrint("juego: llego el video");
         }
         if (e == ST_TERMINO) {
            juego_fin(jugando ? "Terminó la partida" : "No se pudo conectar el video", motivo);
            fallo = 1;
            break;
         }
         if (xc_ahora_ms() - ultimoKeepalive >= 15000) {
            ultimoKeepalive = xc_ahora_ms();
            RedRespuesta r;
            if (gs_pedir("POST", ruta, NULL, &r) != 0 || r.estado < 200 || r.estado >= 300) {
               WHBLogPrintf("juego: keepalive: HTTP %ld %s", r.estado, r.error);
            }
            red_liberar(&r);
         }
         OSSleepTicks(OSMillisecondsToTicks(100));
      }
      if (!fallo) {
         juego_paso("Cerrando la partida...");
      }
   }
   stream_terminar();
   if (sp[0]) {
      RedRespuesta r;
      gs_pedir("DELETE", sp, NULL, &r);
      WHBLogPrintf("juego: sesion cerrada (HTTP %ld)", r.estado);
      red_liberar(&r);
   }
   if (!fallo) {
      juego_estado(XC_LISTO); // la cerro el usuario
   }
   sCasa = 0;
   sDejar = 0;
   sEnJuego = 0;
}

static int hilo(int argc, void *argv)
{
   (void)argc;
   (void)argv;
   while (!sSalir) {
      int p = sPedido;
      sPedido = PEDIDO_NADA;
      if (p == PEDIDO_JUGAR) {
         jugar();
      } else if (p == PEDIDO_CONECTAR) {
         conectar();
      } else if (p == PEDIDO_CERRAR) {
         WHBLogPrint("xcloud: cerrando sesion");
         sesion_borrar();
         free(sGsToken);
         free(sGsTokenCasa);
         sGsToken = sGsTokenCasa = NULL;
         sBaseCasa[0] = 0;
         conectar();
      } else {
         OSSleepTicks(OSMillisecondsToTicks(50));
      }
   }
   return 0;
}

int xc_iniciar(void)
{
   OSInitMutex(&sMutex);
   sInfo.version = 1;
   sInfo.estado = XC_TRABAJANDO;
   snprintf(sInfo.paso, sizeof(sInfo.paso), "%s", T("Preparando..."));
   sHilo = memalign(16, sizeof(OSThread));
   sPila = memalign(16, PILA);
   if (!sHilo || !sPila) {
      return -1;
   }
   memset(sHilo, 0, sizeof(OSThread));
   // nucleo 2: el 1 es el del ciclo principal (pantalla y botones)
   if (!OSCreateThread(sHilo, hilo, 0, NULL, sPila + PILA, PILA, 16, OS_THREAD_ATTRIB_AFFINITY_CPU2)) {
      return -1;
   }
   OSSetThreadName(sHilo, "GreenU red");
   OSResumeThread(sHilo);
   return 0;
}

void xc_conectar(void)
{
   sPedido = PEDIDO_CONECTAR;
}

void xc_cerrar_sesion(void)
{
   sPedido = PEDIDO_CERRAR;
}

void xc_jugar(int indice)
{
   OSLockMutex(&sMutex);
   if (sInfo.estado != XC_LISTO || indice < 0 || indice >= sInfo.numJuegos) {
      OSUnlockMutex(&sMutex);
      return;
   }
   snprintf(sPedidoTitulo, sizeof(sPedidoTitulo), "%s", sInfo.juegos[indice].titleId);
   snprintf(sPedidoNombre, sizeof(sPedidoNombre), "%s", sInfo.juegos[indice].nombre);
   snprintf(sInfo.juego, sizeof(sInfo.juego), "%s", sInfo.juegos[indice].nombre);
   sInfo.casa = 0;
   sInfo.estado = XC_PREPARANDO;
   snprintf(sInfo.paso, sizeof(sInfo.paso), "%s", T("Preparando..."));
   sInfo.error[0] = sInfo.detalle[0] = 0;
   sInfo.version++;
   OSUnlockMutex(&sMutex);
   sPedidoCasa = 0;
   sDejar = 0;
   sPedido = PEDIDO_JUGAR;
}

void xc_jugar_consola(int indice)
{
   OSLockMutex(&sMutex);
   if (sInfo.estado != XC_LISTO || indice < 0 || indice >= sInfo.numConsolas) {
      OSUnlockMutex(&sMutex);
      return;
   }
   const XcConsola *c = &sInfo.consolas[indice];
   snprintf(sPedidoTitulo, sizeof(sPedidoTitulo), "%s", c->serverId);
   snprintf(sPedidoNombre, sizeof(sPedidoNombre), "%s", c->nombre[0] ? c->nombre : T("Tu Xbox"));
   snprintf(sInfo.juego, sizeof(sInfo.juego), "%s", sPedidoNombre);
   sInfo.casa = 1;
   sInfo.estado = XC_PREPARANDO;
   snprintf(sInfo.paso, sizeof(sInfo.paso), "%s", T("Preparando..."));
   sInfo.error[0] = sInfo.detalle[0] = 0;
   sInfo.version++;
   OSUnlockMutex(&sMutex);
   sPedidoCasa = 1;
   sDejar = 0;
   sPedido = PEDIDO_JUGAR;
}

void xc_dejar(void)
{
   sDejar = 1;
}

void xc_volver(void)
{
   OSLockMutex(&sMutex);
   if (sInfo.estado == XC_FIN_JUEGO) {
      sInfo.estado = XC_LISTO;
      sInfo.version++;
   }
   OSUnlockMutex(&sMutex);
}

int xc_terminar(void)
{
   if (!sHilo) {
      return 0;
   }
   // si se esta jugando, que alcance a cerrar la sesion en la nube (DELETE) antes de cortar la red
   if (sEnJuego || sPedido == PEDIDO_JUGAR) {
      sDejar = 1;
      for (int i = 0; i < 60 && (sEnJuego || sPedido == PEDIDO_JUGAR); i++) {
         OSSleepTicks(OSMillisecondsToTicks(50));
      }
   }
   sSalir = 1;
   red_cancelar();
   if (plat_wiiu_esperar_hilo(sHilo, 5000) != 0) {
      WHBLogPrint("xcloud: el hilo de red no termino en 5 s");
      return -1; // sigue corriendo: no se libera nada
   }
   free(sHilo);
   free(sPila);
   sHilo = NULL;
   sPila = NULL;
   free(sRefresh);
   free(sGsToken);
   free(sGsTokenCasa);
   sRefresh = sGsToken = sGsTokenCasa = NULL;
   return 0;
}
