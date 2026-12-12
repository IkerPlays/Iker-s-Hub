# Iker's Hub

Juegos, apps y File Manager para Nintendo 3DS con CFW (Luma3DS). De Iker's Studio.

## Instalar

Descarga del [último release](https://github.com/IkerPlays/Iker-s-Hub/releases/latest):
`IkersHub.cia` (instalar con FBI) o `IkersHub.3dsx` (copiar a `sdmc:/3ds/`).

## Poner en marcha la web (una sola vez)

1. **Supabase**: crea un proyecto, abre *SQL Editor*, pega `supabase/schema.sql` y ejecútalo.
2. **Netlify**: conecta este repositorio a un sitio. `netlify.toml` ya lo configura todo.
3. En Netlify, *Environment variables*:
   - `SUPABASE_URL`: la URL del proyecto.
   - `SUPABASE_PUBLISHABLE_KEY`: la clave publishable (`sb_publishable_...`). Es la única que llega al navegador.
   - `SUPABASE_SECRET_KEY`: la clave secret (`sb_secret_...`). Solo la usa el servidor para guardar propuestas.
   - `GITHUB_TOKEN`: token *fine-grained* de este repositorio con **Issues: Read and write**.
4. Vuelve a desplegar.
5. En GitHub, *Settings > Secrets and variables > Actions*: `SUPABASE_URL` y `SUPABASE_SECRET_KEY`.
6. En Supabase, *Authentication > URL Configuration*, pon como *Site URL* la dirección de Netlify.
7. Crea tu cuenta en la web y hazte admin con el `insert` del final de `schema.sql`.

La app usa la dirección de `config/web_url.txt`. Si tu web tiene otra, cámbiala ahí (o en *Ajustes > Servidor*).

## Propuestas

Solo los admins publican. Un usuario envía una propuesta en la web, se abre un issue
con la etiqueta `propuesta` y los admins ven un aviso. Se acepta desde la web o poniendo
en el issue la etiqueta `aceptado` (`rechazado` para descartarla).

## Publicar versiones

El archivo `VERSION` manda. Al hacer push a `main`:

| VERSION | Resultado |
|---|---|
| `1.1.0` | release **stable** |
| `1.0.1-dev.1` | **devbuild** (prerelease) |
| una versión ya publicada | solo compila y prueba |

Regla: arreglos pequeños o pocos cambios, devbuild; muchas funciones o arreglos, stable.
Las notas de cada versión van en `notes/<version>.md`.

Las consolas solo reciben devbuilds con *Ajustes > Recibir devbuilds*.

## Catálogo

Mientras estás en los menús, la app lo pide en segundo plano: cada 5 segundos si estás tocando algo
y cada 45 si llevas un minuto parado (se para mientras descargas). Si no ha cambiado no se vuelve a
bajar. El servidor lo guarda 10 segundos, así que un cambio tarda unos segundos en verse; un release
nuevo tarda 1 o 2 minutos (10 si Netlify no tiene `GITHUB_TOKEN`). La última copia
se guarda en `sdmc:/3ds/IkersHub/catalog.json`.

## Controles

- Listas: cruceta, A, B, o tocar (tocar dos veces abre).
- Menús de botones: cruceta y A, o tocar.
- Teclado (propio de la app): B borra, X espacio, Y mayúsculas, START acepta, SELECT cancela.
- File Manager: X marca, Y abre las acciones, B sube de carpeta, START sale.
- Recibir desde el PC: `sendurls.py` / `servefiles.py` de FBI, puerto 5000.
- Enviar desde el móvil: File Manager → Móvil, abre en el navegador la dirección que sale y escribe el
  código. Los archivos van a `SD:/3ds/IkersHub/received/` (puerto 8000).
- Imágenes PNG, JPG y BMP: Y → Ver imagen.

## Música y temas

En *Ajustes*: **Tema** (Crema, Oscuro, Océano, Rosa, Bosque), **Música** (tres canciones propias o tus
MP3/WAV de `SD:/3ds/IkersHub/music/`), volumen y sonidos de botones. Para que suene, la consola
necesita el firmware DSP: Rosalina (L + abajo + SELECT) → *Miscellaneous options* → *Dump DSP
firmware*. El MP3 se lee con [dr_mp3](https://github.com/mackron/dr_libs) (dominio público).

## Descargas

Van a una cola en segundo plano: puedes seguir navegando. Si se corta la red o cierras la app,
siguen por donde iban. Si ya tienes el juego, se sobrescribe.

## Repositorios

Valen GitHub (`usuario/repo` o enlace), GitLab, Codeberg y Gitea (enlace). La versión, las
descargas y las novedades salen del último release. En GitLab, los `.cia` y `.3dsx` pueden
estar como enlaces del release (*Release assets*) o adjuntos en su descripción.

## Iconos, capturas y novedades

- Iconos y capturas: rellena los campos al proponer, o sube al release de GitHub archivos
  llamados `icon*.png` y `screenshot*.png`. Solo valen imágenes alojadas en esas cuatro webs.
- Si no hay nada de eso, se buscan en el repositorio: `icon.png` o `logo.png`, carpetas
  `screenshots/`, `capturas/`… y las imágenes del README.
- Novedades: salen del texto del último release.
- Banner 3D: si el repositorio tiene un `.cgfx`, o un `banner.bnr`/`banner.bin`, la página
  del juego enseña el modelo y se puede girar. (Los banners de una sola imagen no cuentan.)

## Añadir muchos de golpe

Los admins tienen en «Publicar» el botón **Importar .json**: una lista (o `{"items": [...]}`)
con `type` (`game`/`app`), `name`, `author` y `github_repo` o `cia_url`/`dsx_url`; opcionales
`category`, `description`, `version`, `icon_url` y `screenshots`. Los que ya están no se repiten.

## La web

Cada cosa tiene su dirección: `/juego/nombre`, `/app/nombre`, `/juegos`, `/apps`, `/autor/nombre`.
La página de cada juego enseña todos los releases, el README y los datos del repositorio
(estrellas, licencia, lenguajes, colaboradores). El botón de apoyar sale de `.github/FUNDING.yml`.
Las valoraciones y los avisos de problemas necesitan cuenta; cada aviso abre un issue.
El QR **Abrir en la 3DS** de cada ficha, escaneado con Iker's Hub, abre esa ficha en la consola.
La web sale en el idioma del navegador (12 idiomas) y se puede cambiar arriba. El panel de
administración está en español.

## Partidas guardadas

En *File Manager > Títulos*: copiar, restaurar y borrar copias. Se guardan en
`sdmc:/3ds/IkersHub/saves/`. Antes de restaurar se copia la partida actual.
Los **datos extra** (donde guardan muchos juegos) se copian aparte, en
`SD:/3ds/IkersHub/extdata/`. No tienen «deshacer» del sistema: antes de restaurar se copian los
actuales y, si algo falla, se vuelven a poner. Cierra el juego antes.

## Actualizar la base de datos

Cuando cambie `supabase/schema.sql`, vuelve a ejecutarlo entero en el *SQL Editor*. No borra datos.

## Compilar y probar

```sh
# app (con devkitPro y romfs/cacert.pem de https://curl.se/ca/cacert.pem)
make
# pruebas en el PC
make -C tests
node --test tests/*.test.mjs
```

## Licencias de terceros

cJSON (MIT), quirc (ISC) y stb_image (MIT o dominio público), en `vendor/`.
