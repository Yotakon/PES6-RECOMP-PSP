# 62 — Inventario de estadios PS2 y texturas ausentes (16/12/2026)

Barrido completo de `~/pes6data/ps2_0_text.afs` (9806 entradas): se descomprimieron los
contenedores normales (`00060000`/`00060100` y variantes), las entradas K con clave XOR
(`+0x10..0x1F`, 1145 entradas descifradas, mayoría kits) y se leyeron las 421 entradas TXS
de `build/ps2/s_text.afs` (1240 imágenes). Se catalogaron 1446 IDs de textura PS2 en
paquetes normales (2829 contando los IDs locales de las K).

## Hallazgos

- **Entrada `base+9` ignorada por el importador.** El paquete de `base+9` (p. ej. 7610 en
  Nou Camp) no tiene el contenedor externo de 5 bloques del paquete principal: tiene 2
  bloques. `package_parts()` falla y `p6_import.py` no lee ni sus modelos ni sus texturas.
  En Nou Camp contiene 2 modelos (1595 triángulos) y 3 texturas (`0x276d`, `0x276e`,
  `0x276f`); los modelos referencian `0x27d8`, `0x27d9` y `0x2b03`.
- **Banco compartido en la entrada 6940.** Contiene 12 texturas (`0x2af8`..`0x2b03`,
  128×128/256×256) fuera del paquete principal de cada estadio. `0x2b03` la referencian
  modelos de Nou Camp (principal, `base+9` y público) y no se incluye en el P6PAK porque el
  importador solo mira las texturas de `base+8`.
- **Modelos extra `base+11..`.** Nou Camp es el único estadio con 4 entradas extra antes de
  la siguiente variante (7612..7615; 35 estadios usan 11 entradas por variante con saltos de
  11). 7612/7613 son contenedores vacíos; 7614/7615 traen 2 modelos de vallas alternativos
  (429+42 triángulos) que referencian `0x2745`, `0x2746` y `0x283c..0x286a`; tampoco se
  importan.
- **60 IDs referenciados ausentes en todo `0_text.afs`** (ni paquetes normales, ni K
  descifradas, ni imágenes TXS de `s_text.afs`):
  - público: `0x2774`..`0x277a` y `0x27d8`..`0x27da` (10 IDs);
  - vallas: `0x283c`..`0x286a` (47 IDs compartidos por los 36 estadios);
  - principal: `0x2752` (94 triángulos en total entre estadios que lo usan);
  - otros: `0x4266`, `0x4267` (referenciados en principal/público/extra de varios estadios).
  Los 36 estadios (variante día despejado) tienen entre 55 y 60 IDs ausentes; los
  triángulos afectados van de ~4 100 a ~18 200 por estadio (p. ej. Nou Camp: 16 737 contando
  público/vallas/base+9/extra). El runtime omite los grupos sin textura, así que ahora mismo
  se dibuja el estadio principal casi completo pero falta parte del público y casi todas
  las vallas.
- **Fondos/bancos ya localizados:** `0x2b03` está en la entrada 6940; el resto de IDs
  ausentes no aparecen en el disco PS2 (`0_text.afs`, `s_text.afs`, `over_PS2.afs`);
  queda por confirmar si el juego los genera en tiempo de ejecución o si están en otra
  fuente (ejecutable/overlay).

## Pendiente

1. Decidir cómo importar público/vallas sin textura (placeholder documentado o excluirlas
   de forma explícita) tras confirmar que los 60 IDs no existen en el disco.
2. Ampliar `p6_import.py`: parseo genérico de paquetes (para `base+9`), inclusión de texturas
   compartidas referenciadas (entrada 6940 / banco global) y revisar las entradas extra
   `base+11..`.
3. Cielo nativo (modelo 0, textura `0x2718`), mezcla alfa/sombras (`0x2724`/`0x273e` ya
   omitidas) y validación visual de los 36 estadios, no solo Nou Camp.
4. Validador automático PASS/WARNING/FAIL + prueba en emulador/dispositivo y decisión sobre
   la migración a P6M único.
