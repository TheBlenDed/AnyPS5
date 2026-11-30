#pragma once

#include "graphics/host_gpu/vulkanCommon.h"

namespace Libs::Graphics {

class Buffer;
class CommandScheduler;
struct GraphicContext;

namespace SparseAddressTable {

bool Supported(const GraphicContext& graphics);
Buffer Create(GraphicContext& graphics, CommandScheduler& scheduler, uint64_t size, vk::BufferUsageFlags usage);
bool Reserve(CommandScheduler& scheduler, uint64_t offset, uint64_t size);
void BeforeSubmit(CommandScheduler& scheduler, vk::Semaphore master, uint64_t previous, uint64_t tick);
void Close(CommandScheduler& scheduler);

} // namespace SparseAddressTable

} // namespace Libs::Graphics
