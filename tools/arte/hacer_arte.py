"""Dibuja el icono y las pantallas de arranque de GreenU (wiiu/greenu/meta/):

  icon.png        128x128   icono del menu de la Wii U
  splash_tv.png   1280x720  pantalla de arranque en la TV
  splash_drc.png  854x480   pantalla de arranque en el GamePad

Una nube verde con un triangulo de "jugar", en los colores de la app (main.c). Todo se dibuja a 4 veces el tamano
y se reduce, para que los bordes salgan suaves. El texto usa la fuente que trae Pillow (Aileron, licencia SIL OFL).

  python -I tools/arte/hacer_arte.py
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

FONDO_ARRIBA = (0x1F, 0x29, 0x2F)
FONDO_ABAJO = (0x0B, 0x0F, 0x12)
VERDE_CLARO = (0x74, 0xCC, 0x62)
VERDE = (0x52, 0xB0, 0x43)
VERDE_OSCURO = (0x3A, 0x8A, 0x30)
BLANCO = (0xF2, 0xF5, 0xF7)

S = 4  # sobremuestreo

AQUI = os.path.dirname(os.path.abspath(__file__))
SALIDA = os.path.join(AQUI, "..", "..", "wiiu", "greenu", "meta")


def degradado(w, h, arriba, abajo):
    """Vertical, de 'arriba' a 'abajo'."""
    col = Image.new("RGB", (1, h))
    for y in range(h):
        t = y / max(1, h - 1)
        col.putpixel((0, y), tuple(round(a + (b - a) * t) for a, b in zip(arriba, abajo)))
    return col.resize((w, h))


def mascara_nube(w, h, cx, cy, ancho):
    """Nube centrada en (cx, cy) de 'ancho' pixeles: tres circulos sobre una base redondeada."""
    m = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(m)
    u = ancho / 360.0  # la nube se diseno en una caja de 360 x 230
    x0, y0 = cx - 180 * u, cy - 115 * u

    def circulo(x, y, r):
        d.ellipse([x0 + (x - r) * u, y0 + (y - r) * u, x0 + (x + r) * u, y0 + (y + r) * u], fill=255)

    d.rounded_rectangle([x0 + 0 * u, y0 + 100 * u, x0 + 360 * u, y0 + 230 * u], radius=65 * u, fill=255)
    circulo(92, 125, 80)
    circulo(186, 95, 95)
    circulo(278, 132, 78)
    # suavizar donde los circulos se juntan con la base (sin muescas)
    return m.filter(ImageFilter.GaussianBlur(ancho * 0.025)).point(lambda v: 255 if v >= 128 else 0)


def triangulo(d, cx, cy, alto, color):
    """Triangulo de 'jugar' con las puntas redondeadas, centrado a la vista en (cx, cy)."""
    ancho = alto * 0.88
    # el centro de masa de un triangulo esta a 1/3 de la base: se corre a la derecha para que se vea centrado
    x0 = cx - ancho * 0.42
    pts = [(x0, cy - alto / 2), (x0, cy + alto / 2), (x0 + ancho, cy)]
    r = alto * 0.09
    d.polygon(pts, fill=color)
    # puntas redondeadas: un trazo grueso con uniones redondas encima del poligono
    d.line(pts + [pts[0]], fill=color, width=int(r * 2), joint="curve")
    for x, y in pts:
        d.ellipse([x - r, y - r, x + r, y + r], fill=color)


def logo(lienzo, cx, cy, ancho):
    """Nube con degradado, sombra suave y el triangulo, dibujada sobre 'lienzo' (RGB)."""
    w, h = lienzo.size
    m = mascara_nube(w, h, cx, cy, ancho)
    # sombra
    sombra = m.filter(ImageFilter.GaussianBlur(ancho * 0.035))
    capa = Image.new("RGB", (w, h), (0, 0, 0))
    lienzo.paste(capa, (0, int(ancho * 0.03)), sombra.point(lambda v: v * 0.55))
    # nube con degradado de arriba (claro) a abajo (oscuro)
    alto = ancho * 230 / 360
    arriba = int(cy - alto / 2)
    verde = Image.new("RGB", (w, h), VERDE_CLARO)
    tira = degradado(w, int(alto) + 1, VERDE_CLARO, VERDE_OSCURO)
    verde.paste(tira, (0, max(0, arriba)))
    lienzo.paste(verde, (0, 0), m)
    d = ImageDraw.Draw(lienzo)
    triangulo(d, cx, cy + alto * 0.08, alto * 0.42, BLANCO)


def icono():
    n = 128 * S
    im = degradado(n, n, FONDO_ARRIBA, FONDO_ABAJO)
    logo(im, n / 2, n * 0.5, n * 0.78)
    return im.resize((128, 128), Image.LANCZOS)


def splash(w, h):
    W, H = w * S, h * S
    im = degradado(W, H, FONDO_ARRIBA, FONDO_ABAJO)
    ancho_logo = H * 0.36
    logo(im, W / 2, H * 0.40, ancho_logo)
    d = ImageDraw.Draw(im)
    tam = int(H * 0.13)
    f = ImageFont.load_default(size=tam)
    texto = "GreenU"
    grosor = int(tam * 0.022)  # Aileron solo viene en normal: un borde del mismo color la hace negrita
    aire = tam * 0.045         # y un poco de aire entre letras para que no se peguen
    anchos = [d.textlength(c, font=f) + 2 * grosor for c in texto]
    total = sum(anchos) + aire * (len(texto) - 1)
    tx, ty = (W - total) / 2, H * 0.66
    for c, a in zip(texto, anchos):
        d.text((tx + grosor, ty), c, font=f, fill=BLANCO, stroke_width=grosor, stroke_fill=BLANCO)
        tx += a + aire
    # rayita verde debajo
    lw = W * 0.08
    d.rounded_rectangle([W / 2 - lw / 2, H * 0.86, W / 2 + lw / 2, H * 0.86 + H * 0.012], radius=H * 0.006,
                        fill=VERDE)
    return im.resize((w, h), Image.LANCZOS)


def main():
    os.makedirs(SALIDA, exist_ok=True)
    icono().save(os.path.join(SALIDA, "icon.png"))
    splash(1280, 720).save(os.path.join(SALIDA, "splash_tv.png"))
    splash(854, 480).save(os.path.join(SALIDA, "splash_drc.png"))
    print("listo:", os.path.normpath(SALIDA))


if __name__ == "__main__":
    sys.exit(main())
