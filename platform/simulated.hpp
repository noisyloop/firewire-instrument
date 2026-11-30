#pragma once
#include <array>
#include <cstddef>
namespace fwi {
enum class Model { fw410, fw1814 };
struct SimulatedBackend {
 Model model;
 std::array<float,8> inputs{},outputs{};
 std::size_t input_count()const noexcept{return model==Model::fw410?2:8;}
 std::size_t output_count()const noexcept{return model==Model::fw410?8:4;}
 void write(const std::array<float,8>& frame) noexcept {outputs={};for(std::size_t i=0;i<output_count();++i)outputs[i]=frame[i];}
};
}
