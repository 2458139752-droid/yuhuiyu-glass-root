#!/bin/bash
# 玉惠玉 Root 版打包：NDK 编译守护进程 ELF + aapt2/javac/d8/zipalign/apksigner
set -euo pipefail
export LANG=C.UTF-8 LC_ALL=C.UTF-8
PROJ="$HOME/workspace/audit/akun/yuhuiyu-glass-root"
TC="$HOME/workspace/android-toolchain"
JAVA="$TC/jdk17/bin"; BT="$TC/sdk/build-tools/35.0.0"
JAR="$TC/sdk/platforms/android-35/android.jar"
export JAVA_HOME="$TC/jdk17"
KEY="$HOME/workspace/audit/akun/caicai-dev.jks"
DEST="$HOME/workspace/your_files/玉惠玉玻璃-Root版.apk"
OUT="$HOME/workspace/audit/akun/build/glass-root"
mkdir -p "$HOME/workspace/your_files"

(cd "$PROJ" && "$TC/android-ndk-r26d/ndk-build" -j1)

rm -rf "$OUT"; mkdir -p "$OUT/classes" "$OUT/dex" "$OUT/gen"
"$BT/aapt2" compile --dir "$PROJ/res" -o "$OUT/res.zip"
"$BT/aapt2" link -o "$OUT/base.apk" --manifest "$PROJ/AndroidManifest.xml" \
  -I "$JAR" --java "$OUT/gen" "$OUT/res.zip"
find "$PROJ/src" "$OUT/gen" -name '*.java' > "$OUT/sources.txt"
"$JAVA/javac" -encoding UTF-8 -source 8 -target 8 -classpath "$JAR" \
  -d "$OUT/classes" @"$OUT/sources.txt"
find "$OUT/classes" -name '*.class' > "$OUT/class-list.txt"
"$JAVA/java" -cp "$BT/lib/d8.jar" com.android.tools.r8.D8 --min-api 21 \
  --lib "$JAR" --output "$OUT/dex" @"$OUT/class-list.txt"

python3 - "$OUT/base.apk" "$OUT/dex/classes.dex" "$OUT/unsigned.apk" "$PROJ" <<'PY'
import sys, zipfile
base, dex, out, proj = sys.argv[1:5]
with zipfile.ZipFile(base) as zin, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zout:
    for item in zin.infolist():
        if item.filename == "resources.arsc":
            info = zipfile.ZipInfo(item.filename, date_time=item.date_time)
            info.compress_type = zipfile.ZIP_STORED
            info.external_attr = item.external_attr
            zout.writestr(info, zin.read(item.filename))
        else:
            zout.writestr(item.filename, zin.read(item.filename))
    zout.write(dex, "classes.dex")
    # Root 守护进程 ELF 放 assets，主页释放到 /data/local/tmp 以 su 启动
    info = zipfile.ZipInfo("assets/yuhuiyu_root")
    info.compress_type = zipfile.ZIP_STORED
    info.external_attr = 0o755 << 16
    with open(proj + "/libs/arm64-v8a/yuhuiyu_root", "rb") as f:
        zout.writestr(info, f.read())
    zout.write(proj + "/assets/bg_landscape.jpg", "assets/bg_landscape.jpg")
    zout.write(proj + "/assets/bg_portrait.jpg", "assets/bg_portrait.jpg")
    zout.write(proj + "/assets/bg_starry.jpg", "assets/bg_starry.jpg")
    zout.write(proj + "/assets/bg_rhone.jpg", "assets/bg_rhone.jpg")
    zout.write(proj + "/LICENSE", "assets/LICENSE.txt")
PY

"$BT/zipalign" -f -p 4 "$OUT/unsigned.apk" "$OUT/aligned.apk"
"$JAVA/java" -jar "$BT/lib/apksigner.jar" sign --ks "$KEY" --ks-pass pass:android \
  --key-pass pass:android --ks-key-alias caicai --out "$DEST" "$OUT/aligned.apk"
"$JAVA/java" -jar "$BT/lib/apksigner.jar" verify --verbose "$DEST"
"$BT/aapt2" dump badging "$DEST" | head -4
ls -lh "$DEST"
