// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <magic_enum/magic_enum.hpp>

#include "common/alignment.h"
#include "common/config.h"
#include "core/debug_state.h"
#include "core/memory/kernel.h"
#include "video_core/amdgpu/liverpool.h"
#include "video_core/buffer_cache/buffer.h"
#include "video_core/buffer_cache/buffer_cache.h"
#include "video_core/buffer_cache/memory_tracker.h"
#include "video_core/buffer_cache/region_definitions.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/texture_cache/texture_cache.h"

#include <vk_mem_alloc.h>

namespace VideoCore {

static constexpr size_t GDS_BUFFER_SIZE = 64_KB;
static constexpr size_t STREAM_BUFFER_SIZE = 128_MB;

static constexpr u64 GC_INTERVAL_FRAMES = 30;
static constexpr u64 GC_IDLE_FRAMES = 300;
static constexpr u64 GC_MIN_UNMAPPED_SIZE = 64_MB;
static constexpr u64 GC_MIN_UNMAPPED_SIZE_CRITICAL = 8_MB;
static constexpr u64 GC_MIN_IDLE_SIZE = 32_MB;
static constexpr u64 GC_MAX_IDLE_SIZE = 256_MB;

static constexpr auto ARENA_USAGE =
    vk::BufferUsageFlagBits::eTransferSrc | vk::BufferUsageFlagBits::eTransferDst |
    vk::BufferUsageFlagBits::eUniformBuffer | vk::BufferUsageFlagBits::eStorageBuffer |
    vk::BufferUsageFlagBits::eIndexBuffer | vk::BufferUsageFlagBits::eVertexBuffer |
    vk::BufferUsageFlagBits::eIndirectBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress;

std::optional<u32> FindMemoryType(const vk::PhysicalDeviceMemoryProperties& properties,
                                  vk::MemoryPropertyFlags wanted, u32 memory_type_bits) {
    for (u32 i = 0; i < properties.memoryTypeCount; ++i) {
        if (((memory_type_bits >> i) & 1) == 0) {
            continue;
        }
        const auto flags = properties.memoryTypes[i].propertyFlags;
        if ((flags & wanted) == wanted) {
            return i;
        }
    }
    return std::nullopt;
}

BufferCache::BufferCache(const Vulkan::Instance& instance_, Vulkan::Scheduler& scheduler_,
                         Vulkan::Runtime& runtime_, AmdGpu::Liverpool* liverpool_,
                         TextureCache& texture_cache_, PageManager& tracker)
    : instance{instance_}, scheduler{scheduler_}, runtime{runtime_},
      staging_pool{runtime_.GetStagingPool()}, liverpool{liverpool_},
      memory{Core::Memory::Instance()}, texture_cache{texture_cache_},
      memory_tracker{std::make_unique<MemoryTracker>(tracker)},
      stream_buffer{instance, scheduler, MemoryType::Stream, STREAM_BUFFER_SIZE},
      gds_buffer{instance, 0, GDS_BUFFER_SIZE, MemoryType::Stream, "GDS Buffer"},
      memory_semaphore{instance}, last_used_frames(NUM_USAGE_PAGES) {
    const vk::BufferCreateInfo probe_ci = {
        .flags =
            vk::BufferCreateFlagBits::eSparseBinding | vk::BufferCreateFlagBits::eSparseResidency,
        .size = ARENA_PAGE_SIZE,
        .usage = ARENA_USAGE,
        .sharingMode = vk::SharingMode::eExclusive,
    };
    const vk::DeviceBufferMemoryRequirements req_info = {
        .pCreateInfo = &probe_ci,
    };
    const auto device = instance.GetDevice();
    const auto reqs = device.getBufferMemoryRequirements(req_info).memoryRequirements;
    block_size = Common::AlignUp(std::max<u64>(reqs.alignment, MIN_BLOCK_SIZE), reqs.alignment);
    ASSERT_MSG(std::popcount(block_size) == 1, "Sparse block size {} is not a power of 2",
               block_size);
    block_shift = std::bit_width(block_size) - 1;
    blocks_per_arena_page = ARENA_PAGE_SIZE / block_size;
    blocks_per_arena_page_shift = ARENA_PAGE_BITS - block_shift;
    arena_memory_type_index =
        FindMemoryType(instance.GetMemoryProperties(), vk::MemoryPropertyFlagBits::eDeviceLocal,
                       reqs.memoryTypeBits)
            .value();

    const u64 bda_pagetable_size =
        (blocks_per_arena_page * NUM_ARENA_PAGES) * sizeof(vk::DeviceAddress);
    fault_manager = std::make_unique<FaultManager>(instance, scheduler, *this, block_shift,
                                                   blocks_per_arena_page * NUM_ARENA_PAGES);
    bda_pagetable_buffer = std::make_unique<Buffer>(
        instance, 0, bda_pagetable_size, MemoryType::DeviceLocal, "BDA Page Table Buffer");
    runtime.FillBuffer(bda_pagetable_buffer.get(), 0u, bda_pagetable_size, 0u);
}

BufferCache::~BufferCache() = default;

void BufferCache::TickFrame() {
    ++current_frame;
    if (std::exchange(fault_process_pending, false)) {
        fault_manager->ProcessFaultBuffer();
    }
}

void BufferCache::MapMemory(VAddr device_addr, u64 size) {
    const u64 first_block = device_addr >> block_shift;
    const u64 end_block = Common::AlignUp(device_addr + size, block_size) >> block_shift;
    std::scoped_lock lk{unmapped_mutex};
    unmapped_blocks.Subtract(first_block, end_block);
}

void BufferCache::UnmapMemory(VAddr device_addr, u64 size) {
    memory_tracker->InvalidateRegion(device_addr, size);
    gpu_modified_ranges.Subtract(device_addr, size);

    const u64 first_block = Common::AlignUp(device_addr, block_size) >> block_shift;
    const u64 end_block = (device_addr + size) >> block_shift;
    std::scoped_lock lk{unmapped_mutex};
    resident_ranges.ForEachInRange(first_block, end_block, [&](const Backing& backing) {
        unmapped_blocks.Add(
            {std::max(first_block, backing.start), std::min(end_block, backing.end)});
    });
}

void BufferCache::RunGarbageCollector() {
    if (current_frame % GC_INTERVAL_FRAMES != 0) {
        return;
    }

    const auto size_of = [this](const IntervalList<>& blocks) {
        u64 num_blocks = 0;
        for (const auto& range : blocks) {
            num_blocks += range.end - range.start;
        }
        return num_blocks << block_shift;
    };
    const auto is_idle = [this](const ArenaAllocation& allocation) {
        return std::ranges::all_of(allocation.blocks, [this](const Interval& range) {
            const VAddr start = range.start << block_shift;
            const VAddr end = range.end << block_shift;
            for (u64 page = start >> USAGE_PAGE_BITS; page <= (end - 1) >> USAGE_PAGE_BITS;
                 ++page) {
                if (current_frame - last_used_frames[page] < GC_IDLE_FRAMES) {
                    return false;
                }
            }
            return !IsRegionGpuModified(start, end - start);
        });
    };
    const auto find_idle = [&] {
        IntervalList<> idle_blocks;
        u64 idle_size = 0;
        for (const auto& allocation : allocations) {
            if (idle_size >= GC_MAX_IDLE_SIZE) {
                break;
            }
            if (!is_idle(allocation)) {
                continue;
            }
            idle_size += size_of(allocation.blocks);
            for (const auto& range : allocation.blocks) {
                idle_blocks.Add(range);
            }
        }
        return idle_blocks;
    };

    const bool is_critical = instance.CanReportMemoryUsage() &&
                             instance.GetDeviceMemoryUsage() >= texture_cache.GetCriticalGcMemory();
    const u64 min_unmapped_size =
        is_critical ? GC_MIN_UNMAPPED_SIZE_CRITICAL : GC_MIN_UNMAPPED_SIZE;

    bool release_unmapped{};
    {
        std::scoped_lock lk{unmapped_mutex};
        release_unmapped = size_of(unmapped_blocks) >= min_unmapped_size;
    }
    // Shaders using DMA can access any resident block without it being tracked as used.
    const bool uses_dma = last_dma_frame != 0 && current_frame - last_dma_frame < GC_IDLE_FRAMES;
    const bool release_idle = is_critical && !uses_dma && size_of(find_idle()) >= GC_MIN_IDLE_SIZE;
    if (!release_unmapped && !release_idle) {
        return;
    }

    std::vector<const Buffer*> migrated_arenas;
    for (const Buffer& arena : arenas) {
        if (std::ranges::find(address_space, &arena) == address_space.end()) {
            migrated_arenas.push_back(&arena);
        }
    }

    // Finishing can run deferred operations that use buffers, so select blocks after it.
    scheduler.Finish();
    arenas.remove_if([&](const Buffer& arena) {
        return std::ranges::find(migrated_arenas, &arena) != migrated_arenas.end();
    });

    IntervalList<> blocks;
    if (release_idle) {
        blocks = find_idle();
    }
    if (release_unmapped) {
        std::scoped_lock lk{unmapped_mutex};
        for (const auto& range : unmapped_blocks) {
            blocks.Add(range);
        }
        unmapped_blocks.Clear();
    }
    ReleaseBlocks(blocks);
}

void BufferCache::ReleaseBlocks(const IntervalList<>& blocks) {
    std::vector<ArenaBinds> unbinds;
    for (const auto& range : blocks) {
        resident_ranges.ForEachInRange(range.start, range.end, [&](const Backing& backing) {
            const u64 start = std::max(range.start, backing.start);
            const u64 end = std::min(range.end, backing.end);
            const VAddr device_addr = start << block_shift;
            const u64 size = (end - start) << block_shift;

            const auto* arena = address_space[start >> blocks_per_arena_page_shift];
            auto unbind = std::ranges::find(unbinds, arena, &ArenaBinds::arena);
            if (unbind == unbinds.end()) {
                unbind = unbinds.insert(unbinds.end(), ArenaBinds{.arena = arena});
            }
            unbind->binds.push_back(vk::SparseMemoryBind{
                .resourceOffset = arena->Offset(device_addr),
                .size = size,
            });

            runtime.FillBuffer(bda_pagetable_buffer.get(), start * sizeof(vk::DeviceAddress),
                               (end - start) * sizeof(vk::DeviceAddress), 0u);
            memory_tracker->MarkRegionAsCpuModified(device_addr, size);

            const auto allocation =
                std::ranges::find(allocations, backing.memory, &ArenaAllocation::memory);
            allocation->blocks.Subtract(start, end);
        });
        resident_ranges.Subtract(range.start, range.end);
    }
    if (unbinds.empty()) {
        return;
    }
    runtime.FlushBarriers();

    std::vector<vk::SparseBufferMemoryBindInfo> buffer_binds;
    buffer_binds.reserve(unbinds.size());
    for (const auto& unbind : unbinds) {
        buffer_binds.emplace_back(vk::SparseBufferMemoryBindInfo{
            .buffer = unbind.arena->Handle(),
            .bindCount = static_cast<u32>(unbind.binds.size()),
            .pBinds = unbind.binds.data(),
        });
    }

    const u64 signal_tick = memory_semaphore.NextTick();
    const auto signal_sema = memory_semaphore.Handle();
    const vk::TimelineSemaphoreSubmitInfo timeline_si = {
        .signalSemaphoreValueCount = 1u,
        .pSignalSemaphoreValues = &signal_tick,
    };
    const vk::BindSparseInfo sparse_info = {
        .pNext = &timeline_si,
        .bufferBindCount = static_cast<u32>(buffer_binds.size()),
        .pBufferBinds = buffer_binds.data(),
        .signalSemaphoreCount = 1u,
        .pSignalSemaphores = &signal_sema,
    };
    {
        std::scoped_lock lk{Vulkan::Scheduler::submit_mutex};
        const auto submit_result = instance.GetGraphicsQueue().bindSparse(sparse_info);
        ASSERT_MSG(submit_result == vk::Result::eSuccess, "Failed to unbind arena memory");
    }
    memory_semaphore.Wait(signal_tick);

    const size_t num_freed = std::erase_if(allocations, [this](const ArenaAllocation& allocation) {
        if (!allocation.blocks.Empty()) {
            return false;
        }
        instance.GetDevice().freeMemory(allocation.memory);
        return true;
    });
    LOG_INFO(Render, "Released {} buffer allocations, {} remaining", num_freed, allocations.size());
}

void BufferCache::InvalidateMemory(VAddr device_addr, u64 size, bool assume_locks) {
    if (Config::readbackSpeed() == Config::ReadbackSpeed::Disable) {
        memory_tracker->MarkRegionAsCpuModified(device_addr, size);
        return;
    }
    memory_tracker->InvalidateRegion(device_addr, size, [this, device_addr, size, assume_locks] {
        ReadMemory(device_addr, size, true, assume_locks);
    });
}

void BufferCache::ReadMemory(VAddr device_addr, u64 size, bool is_write, bool assume_locks) {
    const auto flush_request = [this, device_addr, size, is_write] {
        const u32 first_block = device_addr >> block_shift;
        const u32 last_block = (device_addr + size - 1) >> block_shift;
        const auto* arena = GetArena(first_block, last_block);

        // GPU-modified ranges come as many small scattered islands,
        // so the download is widened to a window around the request
        constexpr u64 WindowSize = 512_KB;
        const VAddr arena_end = arena->cpu_addr + arena->size_bytes;
        const VAddr window_start =
            std::max<VAddr>(Common::AlignDown(device_addr, WindowSize), arena->cpu_addr);
        const VAddr window_end = std::min<VAddr>(
            std::max<VAddr>(window_start + WindowSize, device_addr + size), arena_end);
        DownloadMemory(arena, window_start, window_end - window_start);
        if (is_write) {
            memory_tracker->MarkRegionAsCpuModified(device_addr, size);
        }
    };
    if (assume_locks) {
        flush_request();
    } else {
        liverpool->SendCommand<true>(std::move(flush_request));
    }
}

void BufferCache::DownloadMemory(const Buffer* arena, VAddr device_addr, u64 size) {
    boost::container::small_vector<vk::BufferCopy, 1> copies;
    u64 total_size_bytes = 0;
    const VAddr arena_base = arena->cpu_addr;
    memory_tracker->ForEachDownloadRange<false>(device_addr, size, [&](u64 address, u64 size) {
        const auto add_download = [&](VAddr start, VAddr end) {
            const u64 new_offset = start - arena_base;
            const u64 new_size = end - start;
            copies.push_back(vk::BufferCopy{
                .srcOffset = new_offset,
                .dstOffset = total_size_bytes,
                .size = new_size,
            });
            // Align up to avoid cache conflicts
            constexpr u64 align = 64ULL;
            constexpr u64 mask = ~(align - 1ULL);
            total_size_bytes += (new_size + align - 1) & mask;
        };
        gpu_modified_ranges.ForEachInRange(address, size, add_download);
        gpu_modified_ranges.Subtract(address, size);
    });
    if (total_size_bytes == 0) {
        return;
    }
    const auto download = staging_pool.Request(total_size_bytes, VideoCore::MemoryType::HostCached);
    for (auto& copy : copies) {
        copy.dstOffset += download.offset;
    }
    runtime.CopyBuffer(arena, download.buffer, copies);
    scheduler.Finish();

    download.buffer->Invalidate(download.offset, download.size);
    for (const auto& copy : copies) {
        auto* dst_addr = std::bit_cast<u8*>(arena_base + copy.srcOffset);
        memory->TryWriteBacking(dst_addr, download.mapped + (copy.dstOffset - download.offset),
                                copy.size);
    }
    memory_tracker->UnmarkRegionAsGpuModified(device_addr, size, false);
}

std::pair<const Buffer*, u64> BufferCache::ObtainBuffer(VAddr device_addr, u32 size,
                                                        bool is_written, bool is_texel_buffer) {
    // For read-only buffers use device local stream buffer to reduce renderpass breaks.
    if (!is_written && size <= STREAM_THRESHOLD && !IsRegionGpuModified(device_addr, size)) {
        const auto [data, offset] = stream_buffer.Map(size, instance.UniformMinAlignment());
        memory->CopySparseMemory(device_addr, data, size);
        stream_buffer.Commit();
        return {&stream_buffer, offset};
    }
    const u64 first_block = device_addr >> block_shift;
    const u64 last_block = (device_addr + size - 1) >> block_shift;
    const auto* arena = GetArena(first_block, last_block);
    EnsureResident(arena, first_block, last_block);
    const u64 last_usage_page = (device_addr + size - 1) >> USAGE_PAGE_BITS;
    for (u64 page = device_addr >> USAGE_PAGE_BITS; page <= last_usage_page; ++page) {
        last_used_frames[page] = current_frame;
    }
    SynchronizeMemory(arena, device_addr, size, is_written, is_texel_buffer);
    if (is_texel_buffer && !is_written) {
        SynchronizeMemoryFromImage(arena, device_addr, size);
    }
    if (is_written) {
        gpu_modified_ranges.Add(device_addr, size);
    }
    return {arena, arena->Offset(device_addr)};
}

std::pair<const Buffer*, u64> BufferCache::ObtainBufferForImage(VAddr device_addr, u32 size) {
    if (IsRegionGpuModified(device_addr, size)) {
        return ObtainBuffer(device_addr, size, false);
    }
    const auto staging = staging_pool.Request(size, VideoCore::MemoryType::HostUncached,
                                              instance.StorageMinAlignment());
    memory->CopySparseMemory(device_addr, staging.mapped, staging.size);
    staging.Flush();
    return {staging.buffer, staging.offset};
}

bool BufferCache::IsRegionCpuModified(VAddr addr, size_t size) {
    return memory_tracker->IsRegionCpuModified(addr, size);
}

bool BufferCache::IsRegionGpuModified(VAddr addr, size_t size) {
    return memory_tracker->IsRegionGpuModified(addr, size);
}

void BufferCache::MarkRegionAsCpuModified(VAddr addr, u64 size) {
    memory_tracker->MarkRegionAsCpuModified(addr, size);
}

void BufferCache::ProcessFaultBuffer() {
    fault_manager->ProcessFaultBuffer();
}

void BufferCache::SynchronizeDmaBuffers() {
    fault_process_pending = true;
    last_dma_frame = current_frame;
    for (const auto& range : resident_ranges) {
        const u64 page = range.start >> (ARENA_PAGE_BITS - block_shift);
        const VAddr device_addr = range.start << block_shift;
        const u64 size = (range.end - range.start) << block_shift;
        SynchronizeMemory(address_space[page], device_addr, size, false, false);
    }
}

const Buffer* BufferCache::GetArena(u64 first_block, u64 last_block) {
    const u64 first_page = first_block >> blocks_per_arena_page_shift;
    const u64 last_page = last_block >> blocks_per_arena_page_shift;
    ASSERT_MSG(last_page - first_page <= 1,
               "Buffer request cannot span more than two VA arena pages");

    const auto* first_arena = address_space[first_page];
    const auto* last_arena = address_space[last_page];
    if (first_arena == last_arena) {
        if (!first_arena) {
            const u64 base_block = Common::AlignDownPow2<u64>(first_block, blocks_per_arena_page);
            const u64 num_pages = last_page - first_page + 1;
            const auto* new_arena =
                &arenas.emplace_back(instance, base_block << block_shift,
                                     num_pages << ARENA_PAGE_BITS, MemoryType::Sparse);
            address_space[first_page] = new_arena;
            address_space[last_page] = new_arena;
        }
        return address_space[first_page];
    }

    LOG_WARNING(Render, "Migrating arena");

    const u64 first_addr = first_arena ? first_arena->cpu_addr : (first_page << ARENA_PAGE_BITS);
    const u64 first_size = first_arena ? first_arena->size_bytes : ARENA_PAGE_SIZE;
    const u64 last_size = last_arena ? last_arena->size_bytes : ARENA_PAGE_SIZE;

    const u64 base_block = first_addr >> block_shift;
    const u64 total_size = first_size + last_size;
    const u64 end_block = (first_addr + total_size) >> block_shift;
    auto* new_arena = &arenas.emplace_back(instance, first_addr, total_size, MemoryType::Sparse);
    auto* bind = BindsForArena(new_arena);
    resident_ranges.ForEachInRange(base_block, end_block, [&](const Backing& backing) {
        const u64 start = std::max(base_block, backing.start);
        const u64 end = std::min(end_block, backing.end);
        bind->binds.push_back(vk::SparseMemoryBind{
            .resourceOffset = (start - base_block) << block_shift,
            .size = (end - start) << block_shift,
            .memory = backing.memory,
            .memoryOffset = (backing.offset + start - backing.start) << block_shift,
        });
    });

    u64 base_page = first_addr >> ARENA_PAGE_BITS;
    for (u32 page = 0; page < (first_size >> ARENA_PAGE_BITS); ++page) {
        address_space[base_page + page] = new_arena;
    }
    base_page = last_page;
    for (u32 page = 0; page < (last_size >> ARENA_PAGE_BITS); ++page) {
        address_space[base_page + page] = new_arena;
    }
    return new_arena;
}

void BufferCache::EnsureResident(const Buffer* arena, u64 first_block, u64 last_block) {
    u32 resident_blocks{};
    IntervalList bind_ranges;
    resident_ranges.ForEachGap(first_block, last_block + 1, [&](u64 start, u64 end) {
        resident_blocks += end - start;
        bind_ranges.Add({start, end});
    });

    if (bind_ranges.Empty()) {
        return;
    }

    const vk::MemoryAllocateInfo alloc_info = {
        .allocationSize = resident_blocks << block_shift,
        .memoryTypeIndex = arena_memory_type_index,
    };
    const auto device_memory = Vulkan::Check(instance.GetDevice().allocateMemory(alloc_info));
    allocations.push_back({.memory = device_memory, .blocks = bind_ranges});

    boost::container::small_vector<vk::BufferCopy, 8> copies;
    const auto staging =
        staging_pool.Request(resident_blocks * sizeof(vk::DeviceAddress), MemoryType::HostUncached);

    u64 memory_offset{};
    ArenaBinds* binds = BindsForArena(arena);
    auto* bda_addrs = reinterpret_cast<vk::DeviceAddress*>(staging.mapped);
    u64 offset = staging.offset;
    for (const auto& range : bind_ranges) {
        Backing backing;
        backing.start = range.start;
        backing.end = range.end;
        backing.memory = device_memory;
        backing.offset = memory_offset >> block_shift;
        resident_ranges.Add(backing);

        LOG_INFO(Render, "Making range start={}, end={} resident", backing.start, backing.end);

        const auto& bind = binds->binds.emplace_back(vk::SparseMemoryBind{
            .resourceOffset = (range.start << block_shift) - arena->cpu_addr,
            .size = (range.end - range.start) << block_shift,
            .memory = device_memory,
            .memoryOffset = memory_offset,
        });
        memory_offset += bind.size;

        for (u32 block = 0; block < bind.size; block += block_size) {
            *(bda_addrs++) = arena->BufferDeviceAddress() + bind.resourceOffset + block;
        }
        const u64 copy_size = (backing.end - backing.start) * sizeof(vk::DeviceAddress);
        copies.emplace_back(offset, backing.start * sizeof(vk::DeviceAddress), copy_size);
        offset += copy_size;
    }

    staging.Flush();
    runtime.CopyBuffer(staging.buffer, bda_pagetable_buffer.get(), copies);
}

bool BufferCache::SynchronizeMemory(const Buffer* arena, VAddr device_addr, u32 size,
                                    bool is_written, bool is_texel_buffer) {
    boost::container::small_vector<vk::BufferCopy, 4> copies;
    size_t total_size_bytes{};
    memory_tracker->ForEachUploadRange(
        device_addr, size, is_written,
        [&](u64 addr, u64 size) {
            copies.emplace_back(total_size_bytes, addr, size);
            total_size_bytes += size;
        },
        [] {});
    if (!copies.empty()) {
        const auto staging = staging_pool.Request(total_size_bytes, MemoryType::HostUncached);
        for (auto& copy : copies) {
            memory->CopySparseMemory(copy.dstOffset, staging.mapped + copy.srcOffset, copy.size);
            copy.srcOffset += staging.offset;
            copy.dstOffset -= arena->cpu_addr;
        }
        staging.Flush();
        runtime.CopyBuffer(staging.buffer, arena, copies);
    }
    if (is_texel_buffer && !is_written) {
        return SynchronizeMemoryFromImage(arena, device_addr, size);
    }
    return false;
}

bool BufferCache::SynchronizeMemoryFromImage(const Buffer* arena, VAddr device_addr, u32 size) {
    if (auto type = texture_cache.IsMeta(device_addr)) {
        if (*type == TextureCache::MetaType::HTile) {
            static constexpr u32 ZmaskUncompressed = 0xf;
            runtime.FillBuffer(arena, arena->Offset(device_addr), size, ZmaskUncompressed);
            return true;
        } else {
            LOG_WARNING(Render_Vulkan, "Unhandled metadata type {}", magic_enum::enum_name(*type));
        }
    }
    const ImageId image_id = texture_cache.FindImageFromRange(device_addr, size);
    if (!image_id) {
        return false;
    }
    Image& image = texture_cache.GetImage(image_id);
    ASSERT_MSG(device_addr == image.info.guest_address,
               "Texel buffer aliases image subresources {:x} : {:x}", device_addr,
               image.info.guest_address);
    const u64 arena_offset = arena->Offset(device_addr);
    boost::container::small_vector<vk::BufferImageCopy, 8> buffer_copies;
    for (u32 mip = 0; mip < image.info.resources.levels; mip++) {
        const auto& mip_info = image.info.mips_layout[mip];
        const u32 width = std::max(image.info.size.width >> mip, 1u);
        const u32 height = std::max(image.info.size.height >> mip, 1u);
        const u32 depth = std::max(image.info.size.depth >> mip, 1u);
        if (arena_offset + mip_info.offset + mip_info.size > arena->size_bytes) {
            break;
        }
        buffer_copies.push_back(vk::BufferImageCopy{
            .bufferOffset = mip_info.offset,
            .bufferRowLength = mip_info.pitch,
            .bufferImageHeight = mip_info.height,
            .imageSubresource{
                .aspectMask = image.aspect_mask & ~vk::ImageAspectFlagBits::eStencil,
                .mipLevel = mip,
                .baseArrayLayer = 0,
                .layerCount = image.info.resources.layers,
            },
            .imageOffset = {0, 0, 0},
            .imageExtent = {width, height, depth},
        });
    }
    if (buffer_copies.empty()) {
        return false;
    }
    auto& tile_manager = texture_cache.GetTileManager();
    tile_manager.TileImage(image, buffer_copies, arena, arena_offset);
    return true;
}

void BufferCache::SubmitPendingArenaBinds(Vulkan::SubmitInfo& info) {
    if (pending_binds.empty()) {
        return;
    }

    std::vector<vk::SparseBufferMemoryBindInfo> buffer_binds;
    buffer_binds.reserve(pending_binds.size());

    for (const auto& binds : pending_binds) {
        buffer_binds.emplace_back(vk::SparseBufferMemoryBindInfo{
            .buffer = binds.arena->Handle(),
            .bindCount = static_cast<u32>(binds.binds.size()),
            .pBinds = binds.binds.data(),
        });
    }

    const u64 signal_tick = memory_semaphore.NextTick();
    const auto signal_sema = memory_semaphore.Handle();

    const vk::TimelineSemaphoreSubmitInfo timeline_si = {
        .signalSemaphoreValueCount = 1u,
        .pSignalSemaphoreValues = &signal_tick,
    };

    const vk::BindSparseInfo sparse_info = {
        .pNext = &timeline_si,
        .bufferBindCount = static_cast<u32>(buffer_binds.size()),
        .pBufferBinds = buffer_binds.data(),
        .signalSemaphoreCount = 1u,
        .pSignalSemaphores = &signal_sema,
    };

    info.AddWait(signal_sema, signal_tick);
    auto submit_result = instance.GetGraphicsQueue().bindSparse(sparse_info);
    ASSERT_MSG(submit_result != vk::Result::eErrorDeviceLost, "Device lost during submit");

    pending_binds.clear();
}

void BufferCache::FlushSyncBatch(bool from_scheduler) {
    boost::container::small_vector<vk::BufferCopy, 32> copies;
    size_t total_size_bytes = 0;
    for (const auto& range : sync_batch) {
        memory_tracker->ForEachUploadRange(
            range.start, range.end - range.start, range.written,
            [&](u64 addr, u64 range_size) {
                copies.emplace_back(total_size_bytes, addr, range_size);
                total_size_bytes += range_size;
            },
            [] {});
    }
    sync_batch.Clear();
    if (copies.empty()) {
        return;
    }
    const auto staging = staging_pool.Request(total_size_bytes, MemoryType::HostUncached);
    for (auto& copy : copies) {
        memory->CopySparseMemory(copy.dstOffset, staging.mapped + copy.srcOffset, copy.size);
        copy.srcOffset += staging.offset;
    }
    staging.Flush();

    const auto cmdbuf = scheduler.UploadCommandBuffer();

    u32 batch_start = 0;
    u32 batch_end = 0;

    while (true) {
        batch_start = batch_end;
        const auto& copy = copies[batch_start];
        const auto* arena = address_space[copy.dstOffset >> ARENA_PAGE_BITS];

        const auto expand_batch = [&] {
            const auto& copy = copies[batch_end];
            const auto end_page = (copy.dstOffset + copy.size - 1) >> ARENA_PAGE_BITS;
            return address_space[end_page] == arena;
        };
        const auto flush_batch = [&] {
            const auto regions = std::span{copies}.subspan(batch_start, batch_end - batch_start);
            for (auto& copy : regions) {
                copy.dstOffset -= arena->cpu_addr;
            }
            cmdbuf.copyBuffer(staging.buffer->Handle(), arena->Handle(), regions);
        };

        while (batch_end < copies.size() && expand_batch()) {
            ++batch_end;
        }

        // No more copies to examine.
        if (batch_end == copies.size()) {
            flush_batch();
            break;
        }

        // Next copy does not overlap with the current buffer.
        auto end_copy = copies[batch_end];
        const auto* end_arena = address_space[end_copy.dstOffset >> ARENA_PAGE_BITS];
        if (end_arena != arena) {
            flush_batch();
            continue;
        }

        // Next copy partially overlaps with buffer.
        const auto copy_size = end_arena->cpu_addr + end_arena->size_bytes - end_copy.dstOffset;
        copies[batch_end].size = copy_size;
        end_copy.srcOffset += copy_size;
        end_copy.dstOffset += copy_size;
        end_copy.size -= copy_size;
        ++batch_end;
        flush_batch();
        --batch_end;
        copies[batch_end] = end_copy;
    }

    const vk::MemoryBarrier2 memory_barrier = {
        .srcStageMask = vk::PipelineStageFlagBits2::eTransfer,
        .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eAllCommands,
        .dstAccessMask = vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite,
    };
    cmdbuf.pipelineBarrier2(vk::DependencyInfo{
        .dependencyFlags = vk::DependencyFlagBits::eByRegion,
        .memoryBarrierCount = 1u,
        .pMemoryBarriers = &memory_barrier,
    });
    num_flushes_per_frame++;

    if (!from_scheduler) {
        scheduler.BeginSession();
    }
}

} // namespace VideoCore
