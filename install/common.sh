# install/common.sh — the shared part of the ascii-eye installers.
# install/arch.sh and install/cachyos.sh set DISTRO_ID, DISTRO_NAME and SCRIPT_NAME,
# then call install_main "$@". Needs bash 4+, gawk, grep, sed and coreutils: all in Arch's base.

REPO_RAW="https://raw.githubusercontent.com/Tigransharajyan/ascii-eye/main"
PKG="ascii-eye-git"
BIN="/usr/bin/ascii-eye"
THEMES=(amber matrix ice crimson)
THEME_COLORS=(214 77 75 167)
THEME_NOTES=("янтарь и бирюза, по умолчанию" "зелёная, как в «Матрице»" "холодная голубая" "красная")
WALLPAPER_TOOLS=(swaybg hyprpaper swww-daemon swww mpvpaper wpaperd waypaper)
WALLPAPER_DAEMONS=(swaybg hyprpaper swww-daemon mpvpaper wpaperd)
HYPR_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/hypr"
LOG="${XDG_CACHE_HOME:-$HOME/.cache}/ascii-eye-install.log"
SEP=$'\x1f' # separates a file name from grep -n output; file names may contain ':'
SPINNER=(⠋ ⠙ ⠹ ⠸ ⠼ ⠴ ⠦ ⠧ ⠇ ⠏)

THEME=""
ASSUME_YES=0
DO_AUTOSTART=1
DO_START=1
LOCAL_ROOT="${LOCAL_ROOT:-}"

STEP_N=0
STEP_TOTAL=6
STAMP=""
BUILD_DIR=""
KEEPALIVE_PID=""
RUN_PID=""
AUTOSTART_FILE=""
STOP_WALLPAPERS=0
declare -A BACKUPS=()

# ---- look ---------------------------------------------------------------

if [[ -t 1 ]]; then
    TTY_OUT=1
    BOLD=$'\e[1m' RST=$'\e[0m'
    RED=$'\e[38;5;203m' GREEN=$'\e[38;5;114m' YELLOW=$'\e[38;5;221m'
    ACCENT=$'\e[38;5;80m' GRAY=$'\e[38;5;245m'
else
    TTY_OUT=0
    BOLD="" RST="" RED="" GREEN="" YELLOW="" ACCENT="" GRAY=""
fi

color() { if ((TTY_OUT)); then printf '\e[38;5;%sm' "$1"; fi; }
pretty() { printf '%s' "${1/#$HOME/\~}"; }

banner() {
    local lid=$GRAY iris
    iris=$(color 214)
    printf '\n'
    printf '%s       .--~~~~~~~~--.%s\n' "$lid" "$RST"
    printf "%s    .-'    %s.----.%s    '-.%s\n" "$lid" "$iris" "$lid" "$RST"
    printf '%s   (      %s(  %s@@%s  )%s      )%s     %sascii-eye%s\n' \
        "$lid" "$iris" "$BOLD" "$RST$iris" "$lid" "$RST" "$BOLD" "$RST"
    printf "%s    '-.    %s'----'%s    .-'%s      %sустановщик для %s%s\n" \
        "$lid" "$iris" "$lid" "$RST" "$GRAY" "$DISTRO_NAME" "$RST"
    printf "%s       '--~~~~~~~~--'%s\n" "$lid" "$RST"
}

step() {
    STEP_N=$((STEP_N + 1))
    printf '\n%s%s[%d/%d]%s %s%s%s\n' "$BOLD" "$ACCENT" "$STEP_N" "$STEP_TOTAL" "$RST" "$BOLD" "$1" "$RST"
}
ok() { printf '  %s✓%s %s\n' "$GREEN" "$RST" "$*"; }
warn() { printf '  %s!%s %s\n' "$YELLOW" "$RST" "$*"; }
info() { printf '  %s·%s %s\n' "$GRAY" "$RST" "$*"; }
die() {
    printf '\n  %s✗ %s%s\n' "$RED" "$*" "$RST" >&2
    exit 1
}
on_error() { die "Неожиданная ошибка (строка $1). Подробности в логе: $(pretty "$LOG")"; }

# A row of the summary; ${#} counts characters, printf %-Ns would count bytes.
row() {
    local LC_ALL=C.UTF-8 pad
    pad=$((14 - ${#1}))
    ((pad > 0)) || pad=1
    printf '  %s%s%*s%s%s\n' "$GRAY" "$1" "$pad" "" "$RST" "$2"
}

usage() {
    cat <<USAGE
Установка ascii-eye, живого ASCII-глаза вместо обоев для Hyprland, на $DISTRO_NAME.

  curl -fsSL $REPO_RAW/install/$SCRIPT_NAME | bash
  curl -fsSL $REPO_RAW/install/$SCRIPT_NAME | bash -s -- --theme crimson --yes

Флаги:
  -t, --theme NAME   тема: ${THEMES[*]} (без флага спрошу)
  -y, --yes          ничего не спрашивать, на всё отвечать «да»
      --no-autostart не трогать конфиг Hyprland
      --no-start     не запускать глаз сразу после установки
  -h, --help         эта справка

Что делает установщик: ставит base-devel и git, собирает пакет $PKG через makepkg,
прописывает глаз в автозапуск Hyprland (hyprland.lua или hyprland.conf, с резервной
копией), предлагает отключить другие обои и сразу запускает глаз.
Запусти его ещё раз, чтобы обновить программу или сменить тему.
USAGE
}

# ---- running and asking -------------------------------------------------

# run "message" command...: output goes to the log; a spinner while it works.
run() {
    local msg=$1 pid i=0
    shift
    printf '\n==> %s\n$ %s\n' "$msg" "$*" >>"$LOG"
    if ((TTY_OUT)); then
        (trap - ERR INT QUIT; exec "$@") </dev/null >>"$LOG" 2>&1 &
        pid=$!
        RUN_PID=$pid
        while kill -0 "$pid" 2>/dev/null; do
            printf '\r  %s%s%s %s' "$ACCENT" "${SPINNER[i++ % ${#SPINNER[@]}]}" "$RST" "$msg"
            sleep 0.1
        done
        printf '\r\e[K'
        RUN_PID=""
        if wait "$pid"; then
            ok "$msg"
            return 0
        fi
    elif (trap - ERR; "$@") </dev/null >>"$LOG" 2>&1; then
        ok "$msg"
        return 0
    fi
    printf '  %s✗%s %s\n' "$RED" "$RST" "$msg"
    tail -n 15 "$LOG" | sed "s/^/    $GRAY/; s/\$/$RST/"
    die "Не получилось. Полный лог: $(pretty "$LOG")"
}

can_ask() { ((ASSUME_YES == 0)) && { true </dev/tty; } 2>/dev/null; }

# ask_yes "question": the default answer is yes.
ask_yes() {
    local answer=""
    can_ask || return 0
    printf '  %s?%s %s %s[Д/н]%s ' "$ACCENT" "$RST" "$1" "$GRAY" "$RST"
    IFS= read -r answer </dev/tty || answer=""
    [[ ! $answer =~ ^[нНnN] ]]
}

is_theme() {
    local t
    for t in "${THEMES[@]}"; do [[ $t == "$1" ]] && return 0; done
    return 1
}

theme_color() {
    local i
    for i in "${!THEMES[@]}"; do
        if [[ ${THEMES[i]} == "$1" ]]; then printf '%s' "${THEME_COLORS[i]}"; fi
    done
}

parse_args() {
    while (($#)); do
        case $1 in
            -t | --theme)
                (($# >= 2)) || die "После $1 нужно название темы: ${THEMES[*]}"
                THEME=$2
                shift
                ;;
            --theme=*) THEME=${1#*=} ;;
            -y | --yes) ASSUME_YES=1 ;;
            --no-autostart) DO_AUTOSTART=0 ;;
            --no-start) DO_START=0 ;;
            -h | --help)
                usage
                exit 0
                ;;
            *) die "Неизвестный флаг: $1 (список флагов: --help)" ;;
        esac
        shift
    done
    if [[ -n $THEME ]] && ! is_theme "$THEME"; then
        die "Нет темы «$THEME». Есть: ${THEMES[*]}"
    fi
}

# ---- steps ----------------------------------------------------------------

check_system() {
    step "Проверяю систему"
    ((EUID != 0)) || die "Запусти установщик от обычного пользователя, не от root: makepkg не собирает пакеты от root. Пароль sudo я спрошу сам"
    local id="" like="" name=""
    if [[ -r /etc/os-release ]]; then
        id=$(. /etc/os-release && printf '%s' "${ID:-}")
        like=$(. /etc/os-release && printf '%s' "${ID_LIKE:-}")
        name=$(. /etc/os-release && printf '%s' "${PRETTY_NAME:-${NAME:-}}")
    fi
    if [[ $id == "$DISTRO_ID" ]]; then
        ok "${name:-$DISTRO_NAME}"
    elif [[ $id == arch || " $like " == *" arch "* ]]; then
        warn "Это ${name:-$id}, а не $DISTRO_NAME. Продолжаю: система тоже на основе Arch"
    else
        die "Этот установщик для $DISTRO_NAME, а здесь ${name:-неизвестная система}"
    fi
    command -v pacman >/dev/null || die "Не нашёл pacman"
    command -v sudo >/dev/null || die "Нужен sudo: через него ставятся пакеты"
    if pacman -Qq hyprland >/dev/null 2>&1 || command -v Hyprland >/dev/null || command -v hyprland >/dev/null; then
        ok "Hyprland установлен"
    else
        warn "Hyprland не найден, а глаз живёт только в нём. Поставить: sudo pacman -S hyprland"
    fi
}

choose_theme() {
    step "Выбираю тему"
    if [[ -z $THEME ]] && can_ask; then
        local i answer=""
        for i in "${!THEMES[@]}"; do
            printf '    %s%d%s  %s●%s %-8s %s%s%s\n' "$BOLD" $((i + 1)) "$RST" "$(color "${THEME_COLORS[i]}")" "$RST" \
                "${THEMES[i]}" "$GRAY" "${THEME_NOTES[i]}" "$RST"
        done
        printf '  %s?%s Номер или название темы %s[1]%s ' "$ACCENT" "$RST" "$GRAY" "$RST"
        IFS= read -r answer </dev/tty || answer=""
        case $answer in
            "") THEME=${THEMES[0]} ;;
            [1-4]) THEME=${THEMES[answer - 1]} ;;
            *)
                if is_theme "$answer"; then
                    THEME=$answer
                else
                    warn "Не понял «$answer», ставлю ${THEMES[0]}"
                    THEME=${THEMES[0]}
                fi
                ;;
        esac
    fi
    THEME=${THEME:-${THEMES[0]}}
    ok "Тема: $(color "$(theme_color "$THEME")")●$RST $THEME"
}

install_deps() {
    step "Ставлю зависимости"
    info "pacman нужен пароль sudo"
    sudo -v || die "Без sudo пакеты не поставить"
    # Refreshes the sudo timestamp every 50 s; checks each second that the installer still runs.
    (
        trap - ERR
        local tick=0
        while kill -0 "$$" 2>/dev/null; do
            if ((tick++ % 50 == 49)); then sudo -n -v 2>/dev/null || true; fi
            sleep 1
        done
    ) </dev/null >/dev/null 2>&1 &
    KEEPALIVE_PID=$!
    run "base-devel и git" sudo pacman -S --needed --noconfirm base-devel git
}

build_package() {
    step "Собираю пакет $PKG"
    BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/ascii-eye-build.XXXXXX")
    if [[ -n $LOCAL_ROOT && -f $LOCAL_ROOT/PKGBUILD ]]; then
        cp "$LOCAL_ROOT/PKGBUILD" "$BUILD_DIR/"
    else
        run "Скачиваю PKGBUILD" curl -fsSL -o "$BUILD_DIR/PKGBUILD" "$REPO_RAW/PKGBUILD"
    fi
    info "Сборка занимает около минуты"
    run "Собираю и ставлю" makepkg -D "$BUILD_DIR" -sir --noconfirm --needed
    ok "Установлен $(pacman -Q "$PKG" 2>/dev/null || printf '%s' "$PKG")"
}

backup() {
    local file=$1
    [[ -n ${BACKUPS[$file]:-} ]] && return 0
    cp -p -- "$file" "$file.bak-ascii-eye-$STAMP"
    BACKUPS[$file]="$file.bak-ascii-eye-$STAMP"
}

# Puts tmp's content into file, keeping the file's inode (Hyprland watches it).
replace_file() {
    backup "$1"
    cat -- "$2" >"$1"
    rm -f -- "$2"
}

lua_ok() { ! command -v luac >/dev/null || luac -p "$1" 2>>"$LOG"; }

# Exit code: 10 replaced an ascii-eye line, 11 inserted into hyprland.start, 12 appended a block.
read -r -d '' LUA_AUTOSTART_AWK <<'AWK' || true
function is_eye(l) { return l ~ /^[ \t]*hl\.exec_cmd\([ \t]*["\047][^"\047 \t]*ascii-eye[ \t"\047]/ }
function is_start(l) {
    return l ~ /^[ \t]*hl\.on\([ \t]*["\047]hyprland\.start["\047][ \t]*,[ \t]*function[ \t]*\([ \t]*\)[ \t]*$/
}
{
    line[NR] = $0
    cmt[NR] = inblk
    if (!inblk && $0 ~ /^[ \t]*--\[=*\[/ && $0 !~ /\]=*\]/) inblk = 1
    else if (inblk && $0 ~ /\]=*\]/) inblk = 0
    if (!cmt[NR] && is_eye($0)) found = 1
}
END {
    for (i = 1; i <= NR; i++) {
        l = line[i]
        if (found && !cmt[i] && is_eye(l)) {
            match(l, /^[ \t]*/)
            print substr(l, 1, RLENGTH) "hl.exec_cmd(\"" cmd "\")"
            continue
        }
        print l
        if (!found && !inserted && !cmt[i] && is_start(l)) {
            print "    hl.exec_cmd(\"" cmd "\")"
            inserted = 1
        }
    }
    if (!found && !inserted) {
        print ""
        print "-- ascii-eye: живые обои"
        print "hl.on(\"hyprland.start\", function()"
        print "    hl.exec_cmd(\"" cmd "\")"
        print "end)"
    }
    exit found ? 10 : (inserted ? 11 : 12)
}
AWK

# Exit code: 10 if a line was replaced, 0 if the file has none.
read -r -d '' CONF_AUTOSTART_AWK <<'AWK' || true
{
    if ($0 ~ /^[ \t]*exec(-once)?[ \t]*=[ \t]*([^ \t#]*\/)?ascii-eye([ \t]|$)/) {
        match($0, /^[ \t]*/)
        print substr($0, 1, RLENGTH) "exec-once = " cmd
        hit = 1
    } else print
}
END { exit hit ? 10 : 0 }
AWK

# Comments out the lines listed in `lines` (comma separated numbers) with `prefix`.
read -r -d '' COMMENT_AWK <<'AWK' || true
BEGIN { n = split(lines, a, ","); for (i = 1; i <= n; i++) want[a[i]] = 1 }
{
    if (NR in want) {
        match($0, /^[ \t]*/)
        print substr($0, 1, RLENGTH) prefix substr($0, RLENGTH + 1)
    } else print
}
AWK

autostart_lua() {
    local file=$1 cmd=$2 tmp rc=0 msg
    tmp=$(mktemp)
    awk -v cmd="$cmd" "$LUA_AUTOSTART_AWK" "$file" >"$tmp" || rc=$?
    case $rc in
        10) msg="Обновил строку ascii-eye" ;;
        11) msg="Добавил ascii-eye в блок hyprland.start" ;;
        12) msg="Добавил блок автозапуска в конец" ;;
        *)
            rm -f -- "$tmp"
            die "Не смог разобрать $(pretty "$file")"
            ;;
    esac
    if ! lua_ok "$tmp"; then
        rm -f -- "$tmp"
        die "После правки $(pretty "$file") не проходит проверку Lua, файл не тронут. Добавь сам: hl.exec_cmd(\"$cmd\")"
    fi
    AUTOSTART_FILE=$file
    if cmp -s -- "$tmp" "$file"; then
        rm -f -- "$tmp"
        ok "Автозапуск уже настроен: $(pretty "$file")"
        return 0
    fi
    replace_file "$file" "$tmp"
    ok "$msg: $(pretty "$file")"
}

conf_files() { find -L "$HYPR_DIR" -type f -name '*.conf' 2>/dev/null | sort || true; }

autostart_conf() {
    local cmd=$1 file tmp rc found=0
    while IFS= read -r file; do
        tmp=$(mktemp)
        rc=0
        awk -v cmd="$cmd" "$CONF_AUTOSTART_AWK" "$file" >"$tmp" || rc=$?
        if ((rc != 10)); then
            rm -f -- "$tmp"
            ((rc == 0)) || die "Не смог разобрать $(pretty "$file")"
            continue
        fi
        found=1
        AUTOSTART_FILE=$file
        if cmp -s -- "$tmp" "$file"; then
            rm -f -- "$tmp"
            ok "Автозапуск уже настроен: $(pretty "$file")"
        else
            replace_file "$file" "$tmp"
            ok "Обновил строку ascii-eye: $(pretty "$file")"
        fi
    done < <(grep -RlE --include='*.conf' '^[[:space:]]*exec(-once)?[[:space:]]*=[[:space:]]*([^[:space:]#]*/)?ascii-eye([[:space:]]|$)' "$HYPR_DIR" 2>/dev/null || true)
    ((found)) && return 0
    file=$HYPR_DIR/hyprland.conf
    backup "$file"
    printf '\n# ascii-eye: живые обои\nexec-once = %s\n' "$cmd" >>"$file"
    AUTOSTART_FILE=$file
    ok "Добавил exec-once в $(pretty "$file")"
}

# handle_wallpapers lua|conf FILE...: other wallpaper programs would cover the eye.
handle_wallpapers() {
    local mode=$1 tools start_re any_re prefix file hit content num
    shift
    tools=$(IFS='|' && printf '%s' "${WALLPAPER_TOOLS[*]}")
    if [[ $mode == lua ]]; then
        start_re="^[[:space:]]*hl\\.exec_cmd\\([\"'][[:space:]]*($tools)([[:space:]\"']|\$)"
        any_re="^[[:space:]]*hl\\.exec_cmd\\(.*\\b($tools)\\b"
        prefix="-- "
    else
        start_re="^[[:space:]]*exec(-once)?[[:space:]]*=[[:space:]]*($tools)([[:space:]]|\$)"
        any_re="^[[:space:]]*exec(-once)?[[:space:]]*=.*\\b($tools)\\b"
        prefix="# "
    fi
    local hits=() mixed=()
    for file in "$@"; do
        [[ -f $file ]] || continue
        while IFS= read -r hit; do hits+=("$file$SEP$hit"); done < <(grep -nE "$start_re" "$file" || true)
        while IFS= read -r hit; do mixed+=("$file$SEP$hit"); done < <(grep -nE "$any_re" "$file" | grep -vE "^[0-9]+:${start_re#^}" || true)
    done

    if ((${#mixed[@]})); then
        warn "Эти строки запускают обои вместе с другими программами, поправь их сам:"
        for hit in "${mixed[@]}"; do show_line "$hit"; done
    fi
    if ((${#hits[@]} == 0)); then
        for content in "${WALLPAPER_DAEMONS[@]}"; do
            if pgrep -x "$content" >/dev/null 2>&1; then
                warn "Сейчас работает $content: он может закрыть глаз. Убери его из автозапуска"
            fi
        done
        return 0
    fi

    warn "Нашёл запуск других обоев, они могут закрыть глаз:"
    for hit in "${hits[@]}"; do show_line "$hit"; done
    if ! ask_yes "Закомментировать эти строки?"; then
        info "Оставил как есть"
        return 0
    fi
    local changed=0
    for file in "$@"; do
        local lines="" tmp
        for hit in "${hits[@]}"; do
            [[ $hit == "$file$SEP"* ]] || continue
            num=${hit#"$file$SEP"}
            num=${num%%:*}
            lines+="${lines:+,}$num"
        done
        [[ -n $lines ]] || continue
        tmp=$(mktemp)
        awk -v lines="$lines" -v prefix="$prefix" "$COMMENT_AWK" "$file" >"$tmp"
        if [[ $mode == lua ]] && ! lua_ok "$tmp"; then
            rm -f -- "$tmp"
            warn "Не смог аккуратно закомментировать строки в $(pretty "$file"), убери их сам"
            continue
        fi
        replace_file "$file" "$tmp"
        changed=1
    done
    ((changed)) || return 0
    STOP_WALLPAPERS=1
    ok "Закомментировал, старые обои больше не запустятся"
}

# "file<SEP>num:content" -> an indented, readable line.
show_line() {
    local file=${1%%"$SEP"*} rest=${1#*"$SEP"} num content
    num=${rest%%:*}
    content=${rest#*:}
    content=${content#"${content%%[![:space:]]*}"}
    printf '      %s%s:%s%s  %s\n' "$GRAY" "$(pretty "$file")" "$num" "$RST" "$content"
}

configure_autostart() {
    step "Прописываю автозапуск"
    if ((DO_AUTOSTART == 0)); then
        info "Пропускаю: --no-autostart"
        return 0
    fi
    local cmd="$BIN --theme $THEME" files=()
    if [[ -f $HYPR_DIR/hyprland.lua ]]; then
        autostart_lua "$HYPR_DIR/hyprland.lua" "$cmd"
        handle_wallpapers lua "$HYPR_DIR/hyprland.lua"
    elif [[ -f $HYPR_DIR/hyprland.conf ]]; then
        autostart_conf "$cmd"
        mapfile -t files < <(conf_files)
        handle_wallpapers conf "${files[@]}"
    else
        warn "Не нашёл конфиг Hyprland в $(pretty "$HYPR_DIR"). Добавь в автозапуск сам: $cmd"
    fi
}

start_now() {
    step "Запускаю глаз"
    if ((DO_START == 0)); then
        info "Пропускаю: --no-start"
        return 0
    fi
    if [[ -z ${HYPRLAND_INSTANCE_SIGNATURE:-} || -z ${WAYLAND_DISPLAY:-} ]]; then
        info "Сейчас не сессия Hyprland: глаз появится при следующем входе"
        return 0
    fi
    local tool i
    if ((STOP_WALLPAPERS)); then
        for tool in "${WALLPAPER_DAEMONS[@]}"; do
            if pkill -x "$tool" 2>/dev/null; then info "Остановил $tool"; fi
        done
    fi
    pkill -x ascii-eye 2>/dev/null || true
    for ((i = 0; i < 50; i++)); do
        pgrep -x ascii-eye >/dev/null || break
        sleep 0.1
    done
    setsid -f "$BIN" --theme "$THEME" >/dev/null 2>&1 </dev/null
    sleep 1
    if pgrep -x ascii-eye >/dev/null; then
        ok "Глаз на рабочем столе: сверни окна и подвигай мышью"
    else
        warn "Глаз не запустился. Запусти его из терминала, он напишет почему: $BIN --theme $THEME"
    fi
}

summary() {
    local line file version
    line=$(printf '%.0s─' {1..56})
    version=$(pacman -Q "$PKG" 2>/dev/null | cut -d' ' -f2 || true)
    printf '\n  %s%s%s\n' "$GRAY" "$line" "$RST"
    printf '  %s%sГотово!%s ascii-eye установлен\n\n' "$BOLD" "$GREEN" "$RST"
    row "Версия" "${version:-?}"
    row "Тема" "$(color "$(theme_color "$THEME")")●$RST $THEME"
    if [[ -n $AUTOSTART_FILE ]]; then row "Автозапуск" "$(pretty "$AUTOSTART_FILE")"; fi
    for file in "${!BACKUPS[@]}"; do row "Копия" "$(pretty "${BACKUPS[$file]}")"; done
    row "Лог" "$(pretty "$LOG")"
    printf '\n'
    row "Сменить тему" "запусти установщик ещё раз"
    row "Удалить" "sudo pacman -R $PKG"
    if [[ -x $HOME/.local/bin/ascii-eye ]]; then
        row "Старая копия" "~/.local/bin/ascii-eye больше не нужна: rm ~/.local/bin/ascii-eye"
    fi
    printf '  %s%s%s\n\n' "$GRAY" "$line" "$RST"
}

cleanup() {
    if [[ -n $RUN_PID ]]; then
        kill "$RUN_PID" 2>/dev/null || true
        wait "$RUN_PID" 2>/dev/null || true
    fi
    if [[ -n $KEEPALIVE_PID ]]; then kill "$KEEPALIVE_PID" 2>/dev/null || true; fi
    if [[ -n $BUILD_DIR && -d $BUILD_DIR ]]; then rm -rf -- "$BUILD_DIR"; fi
}

install_main() {
    parse_args "$@"
    STAMP=$(date +%Y%m%d-%H%M%S)
    mkdir -p -- "$(dirname -- "$LOG")"
    printf 'ascii-eye %s, %s\n' "$SCRIPT_NAME" "$STAMP" >"$LOG"
    trap cleanup EXIT
    trap 'printf "\n"; exit 130' INT
    trap 'exit 143' TERM
    trap 'on_error $LINENO' ERR
    banner
    check_system
    choose_theme
    install_deps
    build_package
    configure_autostart
    start_now
    summary
}
