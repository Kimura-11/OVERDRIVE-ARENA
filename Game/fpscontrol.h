#pragma once
#include <chrono>
#include <thread>
#include <cstdint>

/**
 * @class FPS
 * @brief 指定したFPSレートで処理を制御するためのユーティリティクラス
 *
 * 指定されたFPSに基づいてフレームごとの待機処理を行うことで、
 * 描画などの処理を安定したフレームレートで実行できるようにします。
 */
class FPS {
public:
    /**
     * @brief デフォルトコンストラクタは禁止
     */
    FPS() = delete;

    /**
     * @brief FPSを指定して初期化
     * @param fps 目標とするフレーム毎秒数
     */
    explicit FPS(uint64_t fps)
        : m_MicrosecondsPerFrame(1000000 / fps),
        m_last_time(std::chrono::steady_clock::now())
    {
    }

    // NOTE(追加):
    // 旧来のCalcDelta()を置き換えるもの。CalcDelta()はgameloop()の一番最初、そのフレームの
    // Tick()が実行される前に呼ばれていた。実際に経過時間を計測し、フレーム間隔を保つために
    // スリープし、自分の処理の最後にm_last_timeを更新しているのはTick()の方なので、
    // CalcDelta()の「now - m_last_time」は、実際の約15msのフレーム長ではなく、直前の
    // Tick()が返ってからこの呼び出しが行われるまでのごくわずかな隙間(数マイクロ秒程度)
    // しか測れていなかった。その結果、gameupdate/gamedraw(ひいてはBulletのStep()や
    // Car::ApplyThrottleの各インパルス)にはほぼ毎フレームほぼゼロのdeltaSecondsが
    // 渡されており、入力を押し続けていてもシミュレーションが実時間でほとんど進まない
    // -- 「速度が固まる」/カクつくという症状として現れていた。Tick()は既にm_delta_timeへ
    // 正しい経過時間を計算済みなので、その値を公開することで、gameloop()が前フレームの
    // 実際の経過時間でこのフレームを駆動できるようにする(可変タイムステップの標準的な
    // パターン: 現在のフレームは直前のフレームで計測された長さを使う)。
    uint64_t GetDeltaTime() const { return m_delta_time; }

    /**
     * @brief 残り時間がある場合のみスリープしてFPSを維持
     *
     * @note m_delta_time は Tick() で更新されていることが前提。
     * フレーム処理時間が指定FPSよりも長い場合（sleep_us <= 0）はスリープしません。
     */
    void Wait() const {
        int64_t sleep_us = static_cast<int64_t>(m_MicrosecondsPerFrame) - static_cast<int64_t>(m_delta_time);
        if (sleep_us > 0) {
            std::this_thread::sleep_for(std::chrono::microseconds(sleep_us));
        }
        // sleep_us <= 0 ならフレームが遅れているため、スリープは行わない
    }

    /**
     * @brief Tickを呼び出すことで、次のフレームまでの待機とdelta_timeの更新を行う
     *
     * この関数により、前フレームからの経過時間を計測し、目標FPSより短い場合には待機します。
     * 再計測後に m_last_time を更新します。
     */
    void Tick() {
        auto now = std::chrono::steady_clock::now();
        auto delta_us = std::chrono::duration_cast<std::chrono::microseconds>(now - m_last_time).count();
        int64_t sleep_us = static_cast<int64_t>(m_MicrosecondsPerFrame) - static_cast<int64_t>(delta_us);
        if (sleep_us > 0) {
            std::this_thread::sleep_for(std::chrono::microseconds(sleep_us));
            now = std::chrono::steady_clock::now(); // スリープ後に再取得
            delta_us = std::chrono::duration_cast<std::chrono::microseconds>(now - m_last_time).count();
        }
        m_last_time = now;
        m_delta_time = delta_us;
    }

private:
    uint64_t m_MicrosecondsPerFrame = 0;  ///< 1フレームあたりの目標時間（マイクロ秒）
    uint64_t m_delta_time = 0;            ///< 前フレームからの経過時間（マイクロ秒）
    std::chrono::steady_clock::time_point m_last_time; ///< 前回Tickまたは初期化時刻
};
