#pragma once
//==============================================================================
// CrowdParams.h(2026-11-30)
//
//   スタジアムの客席の観客(gameplay/Crowd。見た目だけ)の調整値。
//   保存グループ「Crowd」(settings/Crowd.ini)。ラベル(=保存キー)は英語。後から変えないこと
//   (変えると保存済みの値が読まれなくなる)。英数字だけなので、vcxproj の文字コードの個別設定は要らない。
//   ヘッドレスでも保存・読み込みできるように、描画のクラスとは別の静的な構造体にしてある(ArenaDecoParams と同じ形)。
//   既定値は推測の値(実機で決める)。
//==============================================================================

struct CrowdParams {
	bool enabled = true;				// 観客全体。オフ=今までと同じ見た目(何も描かない)

	// --- 配置(変えると人の並びを作り直す) ---
	float spacing = 0.62f;				// 隣の人との間隔[m](段の中心線に沿って)。既定で約5,500人
	int rowsPerTier = 1;				// 1段に並べる列の数(1か2)
	float emptySeatRatio = 0.08f;		// 空席の割合
	float heightMin = 1.60f;			// 背の高さの最小[m]
	float heightMax = 1.85f;			// 背の高さの最大[m]
	float teamColorRatio = 0.75f;		// ゴール裏の応援席で、その側のチーム色の服の割合(残りはどちらでもない色)
	float colorVariation = 0.15f;		// 服の色の明るさのばらつき(0=ばらつきなし)

	// --- 見た目 ---
	float brightness = 1.0f;			// 全体の明るさ(スタジアムに合わせて暗めにしてある)
	float facingClampDegrees = 60.0f;	// 板が客席の正面からカメラの方へ回れる最大の角度[度](0=客席の正面に固定)
	float lodPixels = 6.0f;				// 人の高さが画面でこれ[px]より小さいと、形を1つの塊に単純化し始める
	float minPixels = 1.5f;				// 遠くでも板の幅をこれ[px]より細くしない(そのぶん薄く描く)
	float farColorBlend = 0.6f;			// 遠くの人の服の色を、客席の平均の色へ寄せる強さ(縞模様のちらつき防止)

	// --- 動き ---
	float swayDegrees = 3.0f;			// 普段の揺れの大きさ[度]
	float idleArmRate = 0.06f;			// 普段、手を上げている人の割合
	float jumpHeight = 0.35f;			// ジャンプの高さ[m]
	float jumpRateHz = 2.0f;			// ジャンプの速さ[回/秒](人ごとに±20%ばらつく)

	// --- 盛り上がり度(gameplay/CrowdMood) ---
	float excitedHoldSeconds = 2.5f;	// ゴールの後、最大の盛り上がりを保つ時間[秒](これが「ジャンプの長さ」)
	float decaySeconds = 2.5f;			// その後、平常へ戻る時定数[秒]
	float opponentExcitement = 0.15f;	// 決められた側のチームのファンの盛り上がり度
	float neutralExcitement = 0.6f;		// どちらでもない色の服の人の盛り上がり度
	float replayGoalExcitement = 0.7f;	// リプレイの中のゴールで、上げ直す強さ(ゴールの何倍か)
	float bigHitSpeed = 25.0f;			// この相対速度[m/s]以上でボールに触れたら「おおっ」と少し盛り上がる
	float bigHitExcitement = 0.3f;		// そのときの盛り上がり度
	float postHitExcitement = 0.0f;	// goal frame hit by the ball (2026-12-01). 0 = no reaction (default, decided by ear later)
	float kickoffGoExcitement = 0.2f;	// キックオフの GO のときの盛り上がり度

	static CrowdParams& Get();
};

// ImGui(Tune::)の調整項目。Draw/Collect/Applyの3通りに使い回す(system/TuningStore.h)。保存グループ「Crowd」。
void DrawCrowdTuningUI();
