# クレジット

OVERDRIVE ARENA で使っている素材とライブラリの出典とライセンスです。パスは、ソースコードでは Game\ からの、実行版では Game.exe のあるフォルダからの位置です。

## 自作の素材

- 効果音:assets\sound の WAV のうち、下の「BGM」と「効果音(外部の素材)」の2つを除くすべて。プログラムで一から合成して作りました(自作)。
  - ボールに触れた音・跳ね返り・ゴールの枠に当たった音:ball_hit_soft・ball_hit_medium・ball_hit_hard(各 _01〜_03)、ball_bounce_01〜03、ball_post_01〜03、ball_woosh_01・02
  - 車の音:jump_01・02、jump_double_01・02、flip_01・02、land_01〜03、car_hit_soft_01・02、car_hit_hard_01・02、boost_start_01、boost_loop、supersonic_start_01、supersonic_loop、powerslide_loop、boost_pickup_small_01・02、boost_pickup_big_01
  - 試合と画面の音:countdown_tick_01、countdown_go_01、goal_explosion_01、ゴールの演出の音10種類(goal_fire_01・goal_ice_01・goal_lightning_01・goal_fireworks_01・goal_letters_01・goal_meteor_01・goal_tornado_01・goal_cyber_01・goal_beat_01・goal_aurora_01)、ui_select_01・ui_confirm_01・ui_back_01
  - 観客:crowd_ambience_loop、crowd_cheer_01・02
- 音の一覧:assets\sound\sounds.csv(自作)
- アリーナ:床・壁・天井・ゴール・装飾・空・スタジアム・観客・ブーストパッドは、プログラムで形を作って描いています(自作。画像やモデルの素材は使っていません)。
- ロゴとアイコン:assets\ui\overdrive_arena_logo.png・assets\ui\overdrive_arena_icon.png、Game\overdrive_arena.ico(自作。.ico はアイコンの PNG から作りました)
- シェーダー:shader の HLSL(自作。描画の土台の一部は授業のひな形をもとにしています)

## BGM

- タイトル・メニューの BGM(assets\sound\gravity_drop_menu.wav):「Gravity Drop」
  - 出典:OpenTracks(https://opentracks.jp)
  - 作曲者:ISSEI AIR(作・編曲)
  - 曲の一部を切り出し、ループするように加工して使っています。

## 効果音(外部の素材)

- エンジンのループ音(assets\sound\engine_loop.wav):OtoLogic「NES-Racing01-2(Engine_Loop)」(CC BY 4.0)。48kHz・16bit・モノラルに変換し、音量を変更しました(一部改変)。
  - 表記:効果音:OtoLogic(CC BY 4.0)一部改変
  - OtoLogic:https://otologic.jp
  - ライセンス(CC BY 4.0):https://creativecommons.org/licenses/by/4.0/deed.ja

## 音声ファイルの扱い

同梱している音声ファイル(assets\sound の WAV)を取り出して、このゲーム以外の用途に使うことを禁止します。

## 3D モデル

- ボール(assets\model\ball.obj・assets\texture\ball_albedo.png):Fab「Generic Soccer Ball Low-poly PBR」(Fab Standard License)
  - 出典:https://www.fab.com/listings/c59375c6-c63e-4f23-a34b-a4cb051d47b5
  - ゲームで読み込める形に変換し、テクスチャは 1024×1024 に縮小しました。ゲームに組み込んだ形でだけ同梱しています(素材を単体では配布していません)。
- 車(assets\model\car.obj と、assets\texture の car_atlas_1〜5.png・car_emission.png):「ARCADE: FREE Racing Car」、出品者 Mena
  - 出典:Unity Asset Store(https://assetstore.unity.com/packages/3d/vehicles/land/arcade-free-racing-car-161085)
  - ライセンス:Standard Unity Asset Store EULA(Extension Asset)
  - 元の FBX を、ゲームで読み込める OBJ に変換して使っています。ゲームに組み込んだ形でだけ同梱しています(素材を単体では配布していません)。

## 画像

- エフェクトの画像(assets\effect の circle_05.png・smoke_04.png・smoke_07.png・trace_01.png・trace_06.png):Kenney「Particle Pack」(1.1)、作者 Kenney Vleugels(Kenney.nl)
  - ライセンス:CC0(Creative Commons Zero)。assets\effect\License.txt

## フォント

- Russo One(assets\font\RussoOne-Regular.ttf):Copyright (c) 2011-2012, Jovanny Lemonad(jovanny.ru)
  - ライセンス:SIL Open Font License 1.1。assets\font\OFL.txt
- 日本語の文字は、Windows に入っているメイリオ(C:\Windows\Fonts)をそのまま読んでいます。フォントのファイルは同梱していません。

## ライブラリ

- Bullet Physics 3.24(物理エンジン):zlib License。licenses\Bullet_Physics_3.24_zlib_LICENSE.txt
  - https://github.com/bulletphysics/bullet3
  - ソースコードの zip には、ビルドに要るヘッダーとライブラリだけを Bullet3.24_必要なファイル.zip として入れています(Bullet の LICENSE.txt も入っています)。
- Dear ImGui 1.91.0 WIP(Game\system\imgui):Copyright (c) 2014-2024 Omar Cornut、MIT License。licenses\Dear_ImGui_MIT_LICENSE.txt
  - https://github.com/ocornut/imgui
  - Dear ImGui に入っている既定のフォント ProggyClean:Copyright (c) 2004, 2005 Tristan Grimmer、MIT License(imgui_draw.cpp の表記による)
- SimpleMath(ThirdParty。DirectX Tool Kit の一部):Copyright (c) Microsoft Corporation、MIT License。licenses\SimpleMath_MIT_LICENSE.txt
  - https://github.com/microsoft/DirectXTK
- stb(Game\system の stb_image.h 2.27・stb_perlin.h 0.5、Game\system\imgui の imstb_rectpack.h・imstb_textedit.h・imstb_truetype.h):Sean Barrett、パブリックドメインまたは MIT License の選択。licenses\stb_LICENSE.txt
  - https://github.com/nothings/stb
- DirectX11・XAudio2・X3DAudio・DirectInput・XInput は、Windows SDK に含まれるものを使っています。

## 授業のひな形

描画・入力・シーン管理の土台(Game\system の多く、main.cpp・Application・game.cpp など)は、学校の授業で配られたひな形(DirectX11)をもとにしています。
