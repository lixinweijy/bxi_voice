/***
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-05 17:43:29
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-05 17:45:41
 * @FilePath: /awsome_doubao2/tests/test_downsample/test_downsample.cpp
 * @Description:
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved.
 */
#include "audio_resample.hpp"
#include <iostream>
#include <vector>
#include <chrono>
#include <random>
#include <cstring>
#include <immintrin.h>

// --- 原始版本 ---
static std::vector<uint8_t>
downsample_original(float ratio, const std::vector<uint8_t> &ttsdata)
{
    // 1. 将字节流转为 16bit 样本 (2 字节为一个 sample)

    const int16_t *input = reinterpret_cast<const int16_t *>(ttsdata.data());

    size_t input_samples_count = ttsdata.size() / sizeof(int16_t);

    size_t output_samples_count =

        static_cast<size_t>(input_samples_count / ratio);

    std::vector<int16_t> output_samples;

    output_samples.reserve(output_samples_count);

    for (size_t i = 0; i < output_samples_count; ++i) {
        // 计算在原采样序列中的位置

        double pos = i * ratio;

        size_t index_low = static_cast<size_t>(pos);

        size_t index_high = index_low + 1;

        if (index_high >= input_samples_count) {
            output_samples.push_back(input[index_low]);

            continue;
        }

        // 线性插值计算: y = y0 + (y1 - y0) * fraction

        double fraction = pos - index_low;

        int16_t interpolated_sample = static_cast<int16_t>(

            input[index_low] +

            (input[index_high] - input[index_low]) * fraction);

        output_samples.push_back(interpolated_sample);
    }

    // 2. 将 16bit 样本转回字节流 (uint8_t)

    std::vector<uint8_t> result(output_samples.size() * sizeof(int16_t));

    std::memcpy(result.data(), output_samples.data(), result.size());

    return result;
}

int main()
{
    // 模拟 10 秒 44.1kHz 音频数据 (约 880,000 字节)
    const size_t data_size = 44100 * 10 * sizeof(int16_t);
    std::vector<uint8_t> test_data(data_size);

    std::mt19937 rng(42);
    for (size_t i = 0; i < data_size; ++i)
        test_data[i] = rng() % 256;

    float ratio = 2.0f; // 下采样一倍
    const int iterations = 100;

    std::cout << "--- 性能测试开始 (运行 " << iterations << " 次) ---"
              << std::endl;

    // 测试原始版本
    auto start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < iterations; ++i) {
        auto res = downsample_original(ratio, test_data);
    }
    auto end = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double, std::milli> diff_orig = end - start;
    std::cout << "原始版本耗时: " << diff_orig.count() / iterations << " ms/次"
              << std::endl;

    // 测试优化版本
    start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < iterations; ++i) {
        auto res = konodoki::downsample(ratio, test_data);
    }
    end = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double, std::milli> diff_ultra = end - start;
    std::cout << "SIMD 优化版耗时: " << diff_ultra.count() / iterations
              << " ms/次" << std::endl;

    std::cout << "加速比: " << diff_orig.count() / diff_ultra.count() << "x"
              << std::endl;

    return 0;
}