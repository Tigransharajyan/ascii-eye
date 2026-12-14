<div align="center">

# ascii-eye

**Живой ASCII-глаз вместо обоев для Hyprland.**<br>
Плавно следит за курсором, моргает, скучает, засыпает и почти не тратит ресурсы.

![C11](https://img.shields.io/badge/C11-00599C?style=flat-square&logo=c&logoColor=white)
![Wayland](https://img.shields.io/badge/Wayland-layer--shell-FFBC00?style=flat-square&logo=wayland&logoColor=black)
![Hyprland](https://img.shields.io/badge/Hyprland-58E1FF?style=flat-square&logo=hyprland&logoColor=black)
![Arch Linux](https://img.shields.io/badge/Arch_Linux-1793D1?style=flat-square&logo=archlinux&logoColor=white)
![License: MIT](https://img.shields.io/badge/license-MIT-3DA639?style=flat-square)

<img src="assets/demo.gif" alt="Глаз следит за курсором" width="100%">

</div>

## Что он умеет

- **Следит за курсором** по всему экрану, даже когда курсор над окнами. Поворачивается с инерцией и лёгким перелётом, как настоящий глаз.
- **Моргает** раз в несколько секунд, иногда дважды подряд, а порой и когда резко переводит взгляд.
- **Живёт своей жизнью.** Когда мышь стоит, глаз чуть подрагивает, а через 14 секунд начинает скучающе оглядываться.
- **Засыпает**, если мышь не трогать полторы минуты: веки медленно опускаются, пару раз вздрагивая. Двинешь мышью — проснётся с испуганным двойным морганием.
- **Реагирует.** Прищуривается, если навести курсор прямо на радужку, и распахивается, если резко дёрнуть мышью.
- **Объёмный.** Глазное яблоко — это шар: радужка сплющивается при повороте, а блики на роговице двигаются отдельно от неё.
- **Четыре цветовые темы**, любой моноширинный шрифт.

## Почему он лёгкий

| Состояние | Процессор | Память |
|---|---|---|
| Моргает и оглядывается | ~2–4 % одного ядра | ~2 МБ своей + 8 МБ буфер экрана |
| Спит или закрыт окном на весь экран | почти 0 % | то же |

- Чистый C без браузера и видеокарты: только `wayland-client`, FreeType и fontconfig.
- Новый кадр рисуется, только если картинка сдвинулась хотя бы на полпикселя. Перерисовываются только изменившиеся символы, и композитору отправляется только изменившийся кусок экрана.
- Пока на рабочем столе окно развёрнуто на весь экран, обои полностью замирают. Когда пора проснуться, Hyprland сообщает сам, опрашивать его не нужно.

## Темы

<img src="assets/themes.png" alt="Темы amber, matrix, ice и crimson" width="100%">

Тема выбирается флагом `--theme`: `amber` (по умолчанию), `matrix`, `ice` или `crimson`.

## Установка на Arch Linux и CachyOS

### Быстрая установка одной командой

Arch Linux:

```bash
curl -fsSL https://raw.githubusercontent.com/Tigransharajyan/ascii-eye/main/install/arch.sh | bash
```

CachyOS:

```bash
curl -fsSL https://raw.githubusercontent.com/Tigransharajyan/ascii-eye/main/install/cachyos.sh | bash
```

Установщик ставит `base-devel` и `git`, собирает пакет `ascii-eye-git` через `makepkg` и прописывает глаз в автозапуск Hyprland (`hyprland.lua` или `hyprland.conf`), предварительно сделав резервную копию. Если в автозапуске стоят другие обои (swaybg, hyprpaper, swww…), он предложит их закомментировать, а затем сразу запустит глаз. Без вопросов и с выбранной темой:

```bash
curl -fsSL https://raw.githubusercontent.com/Tigransharajyan/ascii-eye/main/install/arch.sh | bash -s -- --theme crimson --yes
```

Все флаги показывает `bash -s -- --help`. Чтобы обновить программу или сменить тему, запусти установщик ещё раз. Ниже описана ручная установка.

> [!NOTE]
> Инструкция подходит для любого дистрибутива на основе Arch: **CachyOS**, EndeavourOS и других. Команды одинаково работают в bash и в fish, которая стоит по умолчанию в CachyOS.
>
> Нужен именно Hyprland. В KDE Plasma глаз не сможет следить за курсором, а GNOME такие обои не поддерживает вовсе.

### Способ 1. Пакетом через makepkg (рекомендуется)

pacman сам поставит все зависимости, а удалить пакет потом можно одной командой.

```bash
sudo pacman -S --needed base-devel git
git clone https://github.com/Tigransharajyan/ascii-eye.git
cd ascii-eye
makepkg -si
```

Программа установится в `/usr/bin/ascii-eye`, вместе с ней поставится шрифт JetBrains Mono.

### Способ 2. Вручную, в домашнюю папку

```bash
sudo pacman -S --needed base-devel git wayland wayland-protocols freetype2 fontconfig ttf-jetbrains-mono
git clone https://github.com/Tigransharajyan/ascii-eye.git
cd ascii-eye
make
make install
```

Программа установится в `~/.local/bin/ascii-eye`, права root для этого не нужны. Другое место можно задать так: `sudo make install PREFIX=/usr/local`.

### Проверка

Запусти программу из терминала и сверни окна:

```bash
ascii-eye                # после способа 1
~/.local/bin/ascii-eye   # после способа 2
```

На рабочем столе появится глаз. `Ctrl+C` в терминале его закроет.

## Автозапуск

Сначала убери из автозапуска другие обои (`swaybg`, `hyprpaper`, `swww`, `mpvpaper`): они рисуют на том же фоновом слое и могут закрыть глаз.

**Если конфиг на Lua** (`~/.config/hypr/hyprland.lua`):

```lua
hl.on("hyprland.start", function()
    hl.exec_cmd("ascii-eye")
end)
```

Если блок `hl.on("hyprland.start", ...)` уже есть, просто добавь в него строку `hl.exec_cmd("ascii-eye")`.

**Если конфиг классический** (`~/.config/hypr/hyprland.conf`):

```ini
exec-once = ascii-eye
```

В готовых сборках, например в CachyOS, конфиг бывает разбит на несколько файлов. Тогда добавь строку туда, где уже лежит остальной автозапуск. Найти этот файл можно так:

```bash
grep -rl exec-once ~/.config/hypr/
```

После ручной установки (способ 2) пиши полный путь: `~/.local/bin/ascii-eye`. Флаги из раздела ниже добавляются туда же, например `ascii-eye --theme ice`.

Чтобы не перезаходить в систему, запусти глаз прямо сейчас:

```bash
setsid -f ascii-eye >/dev/null 2>&1
```

## Настройки

| Флаг | Что делает | По умолчанию |
|---|---|---|
| `--theme NAME` | тема: `amber`, `matrix`, `ice`, `crimson` | `amber` |
| `--font FAMILY` | моноширинный шрифт | `JetBrains Mono` |
| `--font-size PX` | размер символа в пикселях, от 6 до 96. Чем меньше, тем детальнее глаз, но тем больше работы процессору | `14` |
| `--sleep SECONDS` | через сколько секунд без движения мыши уснуть, `0` — никогда | `90` |
| `--seed N` | зерно случайности: моргания, взгляды, узор радужки | случайное |

Неверные значения (`--font-size abc`, `--theme pink`) программа не принимает и пишет, какой флаг не так.

### Снимок без Wayland

Глаз можно отрисовать в картинку, не запуская обои, например чтобы подобрать тему:

```bash
ascii-eye --dump eye.ppm --theme crimson --dump-cursor 1500,300
magick eye.ppm eye.png
```

Остальные флаги снимка (`--dump-size`, `--dump-time`, `--dump-from`, `--dump-ago`) описаны в `ascii-eye --help`.

## Обновление и удаление

Если ставил установщиком, просто запусти его ещё раз: он пересоберёт пакет и обновит строку автозапуска.

**Пакет** (способ 1). makepkg сам скачает свежую версию с GitHub:

```bash
cd ascii-eye && makepkg -si     # обновить
sudo pacman -R ascii-eye-git    # удалить
```

**Ручная установка** (способ 2):

```bash
cd ascii-eye && git pull && make && make install   # обновить
make uninstall                                     # удалить
```

После обновления перезапусти обои:

```bash
pkill -x ascii-eye; setsid -f ascii-eye >/dev/null 2>&1
```

## Если что-то не так

- **Глаза не видно.** Проверь, что не запущены другие обои: `pgrep -a 'swaybg|hyprpaper|swww|mpvpaper'`. Запусти `ascii-eye` из терминала: если что-то пошло не так, программа напишет почему.
- **Глаз не следит за курсором.** Позицию курсора программа узнаёт у Hyprland через его сокет, поэтому запускать её нужно внутри сессии Hyprland. В других композиторах глаз будет просто смотреть вперёд.
- **Глаз замер.** Если на рабочем столе окно развёрнуто на весь экран, обои специально встают на паузу. Сверни окно, и глаз оживёт.
- **Символы разъехались или выглядят иначе, чем на картинках.** Поставь `ttf-jetbrains-mono` или укажи свой моноширинный шрифт через `--font`. Немоноширинный шрифт программа не возьмёт и подставит системный monospace.
- **Несколько мониторов.** Пока глаз живёт только на одном из них.

## Как это устроено

| Файл | Что делает |
|---|---|
| `eye.c` | «живая» часть: пружина взгляда, моргания, скука, сон |
| `eye_draw.c` | рисует глаз символами: шар, радужка, блики, веки |
| `app.c` | обои через Wayland layer-shell и главный цикл, который спит, пока нечего рисовать |
| `hypr_ipc.c` | курсор и полноэкранные окна через IPC Hyprland |
| `font.c`, `paint.c` | символы в пиксели через FreeType |
| `main.c`, `dump.c` | флаги командной строки и снимок без Wayland |

## Лицензия

[MIT](LICENSE)
