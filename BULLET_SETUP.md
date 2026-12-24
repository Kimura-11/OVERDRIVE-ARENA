# Bullet Physics の置き場所(別の PC でビルドするとき)

このプロジェクトは、物理エンジン Bullet Physics 3.24(zlib ライセンス)を、次の絶対パスで参照しています(Game/Game.vcxproj)。

- ヘッダー: C:\bullet3-3.24\src
- Debug の lib: C:\bullet3-3.24\build\lib\Debug(BulletDynamics_Debug.lib・BulletCollision_Debug.lib・LinearMath_Debug.lib。ランタイムは /MTd)
- Release と ReleaseMT の lib: C:\bullet3-3.24\build\lib\Release(BulletDynamics.lib・BulletCollision.lib・LinearMath.lib。ランタイムは /MT)

Bullet はリポジトリに含めていません。別の PC で開くときは、次のどちらかで用意してください。

## 方法1: 同梱の zip を使う

「Bullet3.24_必要なファイル.zip」を C:\ に展開し、C:\bullet3-3.24\src と C:\bullet3-3.24\build\lib\Debug・Release ができていることを確かめてください。zip には、上の3つのフォルダの中身(ヘッダーと lib)と、Bullet の LICENSE.txt・VERSION だけが入っています。

## 方法2: ソースからビルドする

1. Bullet 3.24 のソース(https://github.com/bulletphysics/bullet3 のタグ 3.24)を C:\bullet3-3.24 に置く。
2. Visual Studio に付いている CMake で、C:\bullet3-3.24\build に Visual Studio 用のプロジェクトを作る(ジェネレーターは Visual Studio、プラットフォームは x64)。設定は USE_MSVC_RUNTIME_LIBRARY_DLL=OFF(ランタイムを static の /MT・/MTd にする)、BUILD_SHARED_LIBS=OFF、USE_DOUBLE_PRECISION=OFF、BUILD_BULLET2_DEMOS・BUILD_CPU_DEMOS・BUILD_OPENGL3_DEMOS・BUILD_EXTRAS・BUILD_UNIT_TESTS・BUILD_PYBULLET は OFF。
3. Debug と Release の構成で、BulletDynamics・BulletCollision・LinearMath をビルドする(C:\bullet3-3.24\build\lib\Debug と Release に lib ができる)。

## ビルドの構成

- Debug: 開発用(ランタイム /MTd)。
- Release: 開発・テスト用(ランタイム /MT)。出力は build\x64\Release\。
- ReleaseMT: 提出用(Release と同じ設定で、出力だけ build\x64\ReleaseMT\。ランタイム /MT)。

どの構成も、Visual C++ のランタイムの DLL(vcruntime・msvcp・ucrtbase)には頼りません。
