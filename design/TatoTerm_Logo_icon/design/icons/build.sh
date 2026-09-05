#!/usr/bin/env bash
# TatoTerm 图标构建：SVG -> Windows .ico + Linux hicolor PNG
# 依赖：rsvg-convert (librsvg)、icotool (icoutils)、optipng（可选）
set -euo pipefail
cd "$(dirname "$0")"

OUT=out
rm -rf "$OUT"
mkdir -p "$OUT/ico"

# 每档用哪个源文件：16/24/32 走手工像素对齐版，其余走主图标
src_for() {
  case "$1" in
    16) echo tatoterm-16.svg ;;
    22|24) echo tatoterm-24.svg ;;
    32) echo tatoterm-32.svg ;;
    *) echo tatoterm.svg ;;
  esac
}

render() { # render <size> <outfile>
  rsvg-convert -w "$1" -h "$1" "$(src_for "$1")" -o "$2"
}

echo "== Windows .ico =="
ICO_SIZES=(16 20 24 32 40 48 64 256)
for s in "${ICO_SIZES[@]}"; do render "$s" "$OUT/ico/$s.png"; done
# 256 帧保持 PNG 压缩（icotool 对 >=256 自动用 PNG 帧）
icotool -c -o "$OUT/tatoterm.ico" \
  $(for s in "${ICO_SIZES[@]}"; do printf '%s ' "$OUT/ico/$s.png"; done)
echo "   -> $OUT/tatoterm.ico"

echo "== Linux hicolor =="
HICOLOR_SIZES=(16 22 24 32 48 64 128 256)
for s in "${HICOLOR_SIZES[@]}"; do
  d="$OUT/hicolor/${s}x${s}/apps"
  mkdir -p "$d"
  render "$s" "$d/tatoterm.png"
done
mkdir -p "$OUT/hicolor/scalable/apps" "$OUT/hicolor/symbolic/apps"
cp tatoterm.svg          "$OUT/hicolor/scalable/apps/tatoterm.svg"
cp tatoterm-symbolic.svg "$OUT/hicolor/symbolic/apps/tatoterm-symbolic.svg"

if command -v optipng >/dev/null 2>&1; then
  echo "== optipng =="
  find "$OUT" -name '*.png' -exec optipng -quiet -o5 {} +
fi

cat <<'EOF'

完成。产物在 out/：
  out/tatoterm.ico                     Windows 资源（编进 .rc）
  out/hicolor/                          Linux 图标主题树

安装（Linux，用户级）：
  cp -r out/hicolor/* ~/.local/share/icons/hicolor/
  gtk-update-icon-cache -f -t ~/.local/share/icons/hicolor

.desktop 里写 Icon=tatoterm（不带扩展名）。
EOF
