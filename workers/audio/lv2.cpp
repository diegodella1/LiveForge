#include "protocol.h"
#include <lilv/lilv.h>
#include <array>
#include <cmath>
#include <fcntl.h>
#include <memory>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

using namespace PluginAudio;
namespace {
bool serve(const LilvPlugin *plugin, LilvWorld *world)
{
    const auto node = [world](const char *uri) {
        return std::unique_ptr<LilvNode, decltype(&lilv_node_free)>(lilv_new_uri(world, uri), lilv_node_free);
    };
    const auto input = node(LV2_CORE__InputPort);
    const auto output = node(LV2_CORE__OutputPort);
    const auto audio = node(LV2_CORE__AudioPort);
    const auto control = node(LV2_CORE__ControlPort);
    const auto features = std::unique_ptr<LilvNodes, decltype(&lilv_nodes_free)>(
        lilv_plugin_get_required_features(plugin), lilv_nodes_free);
    if (features && lilv_nodes_size(features.get()))
        return false;

    const auto count = lilv_plugin_get_num_ports(plugin);
    if (count > 256)
        return false;
    std::array<uint32_t, 2> inputs{}, outputs{};
    size_t inCount = 0, outCount = 0;
    std::vector<float> controls(count);
    lilv_plugin_get_port_ranges_float(plugin, nullptr, nullptr, controls.data());
    for (uint32_t i = 0; i < count; ++i) {
        const auto *port = lilv_plugin_get_port_by_index(plugin, i);
        const bool in = lilv_port_is_a(plugin, port, input.get());
        const bool out = lilv_port_is_a(plugin, port, output.get());
        if (in == out)
            return false;
        if (lilv_port_is_a(plugin, port, audio.get())) {
            auto &ports = in ? inputs : outputs;
            auto &used = in ? inCount : outCount;
            if (used == ports.size())
                return false;
            ports[used++] = i;
        } else if (!lilv_port_is_a(plugin, port, control.get())) {
            return false;
        } else if (!in || !std::isfinite(controls[i])) {
            controls[i] = 0.0f;
        }
    }
    if (inCount != inputs.size() || outCount != outputs.size())
        return false;

    auto instance = std::unique_ptr<LilvInstance, decltype(&lilv_instance_free)>(
        lilv_plugin_instantiate(plugin, sampleRate, nullptr), lilv_instance_free);
    if (!instance)
        return false;
    for (uint32_t i = 0; i < count; ++i)
        lilv_instance_connect_port(instance.get(), i, &controls[i]);
    std::array<std::array<float, maxFrames>, 2> dry{}, wet{};
    for (size_t ch = 0; ch < 2; ++ch) {
        lilv_instance_connect_port(instance.get(), inputs[ch], dry[ch].data());
        lilv_instance_connect_port(instance.get(), outputs[ch], wet[ch].data());
    }
    lilv_instance_activate(instance.get());
    if (send(STDIN_FILENO, &ready, sizeof(ready), MSG_NOSIGNAL) == sizeof(ready)) {
        Block block;
        for (;;) {
            const auto bytes = recv(STDIN_FILENO, &block, sizeof(block), MSG_TRUNC);
            if (bytes < ssize_t(blockSize(0)) || !block.sequence || !block.frames
                || block.frames > maxFrames || bytes != ssize_t(blockSize(block.frames)))
                break;
            for (size_t i = 0; i < block.frames; ++i) {
                dry[0][i] = block.stereo[2 * i];
                dry[1][i] = block.stereo[2 * i + 1];
            }
            lilv_instance_run(instance.get(), block.frames);
            for (size_t i = 0; i < block.frames; ++i) {
                block.stereo[2 * i] = wet[0][i];
                block.stereo[2 * i + 1] = wet[1][i];
            }
            if (send(STDIN_FILENO, &block, bytes, MSG_NOSIGNAL) != bytes)
                break;
        }
    }
    lilv_instance_deactivate(instance.get());
    return true;
}
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    // The socket is inherited from the studio. Avoid passing it through another exec.
    if (fcntl(STDIN_FILENO, F_SETFD, FD_CLOEXEC) == -1)
        return 2;
    auto world = std::unique_ptr<LilvWorld, decltype(&lilv_world_free)>(lilv_world_new(), lilv_world_free);
    if (!world)
        return 2;
    auto bundle = std::unique_ptr<LilvNode, decltype(&lilv_node_free)>(
        lilv_new_file_uri(world.get(), nullptr, argv[1]), lilv_node_free);
    auto uri = std::unique_ptr<LilvNode, decltype(&lilv_node_free)>(lilv_new_uri(world.get(), argv[2]), lilv_node_free);
    if (bundle && uri) {
        lilv_world_load_bundle(world.get(), bundle.get());
        const auto *plugin = lilv_plugins_get_by_uri(lilv_world_get_all_plugins(world.get()), uri.get());
        if (plugin && serve(plugin, world.get()))
            return 0;
    }
    send(STDIN_FILENO, &unsupported, sizeof(unsupported), MSG_NOSIGNAL);
    return 3;
}
