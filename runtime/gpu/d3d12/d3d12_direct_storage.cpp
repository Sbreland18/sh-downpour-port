// DirectStorage file reads (d3d12_direct_storage.h).

#include "d3d12_direct_storage.h"

#include "log.h"

#if defined(DOWNPOUR_HAS_DIRECTSTORAGE)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wrl/client.h>

#include <d3d12.h>

#include <dstorage.h>

#include <chrono>
#include <thread>
#include <unordered_map>
#include <vector>

namespace
{
    using Microsoft::WRL::ComPtr;

    // One queue of file-to-memory reads; a status array entry per read in flight, reused once
    // the read is seen complete.
    class DirectStorageStreamer final : public Rhi::FileStreamer
    {
    public:
        static constexpr uint32_t kSlots = 512;

        ~DirectStorageStreamer() override
        {
            // Reads still in flight write into their callers' memory: wait for them (bounded).
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            for (uint32_t i = 0; i < m_slots.size(); i++)
                while (m_slots[i].busy && !m_status->IsComplete(i) && std::chrono::steady_clock::now() < until)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
            m_slots.clear();
            m_status.Reset();
            m_queue.Reset();
            m_factory.Reset();
            if (m_dll != nullptr)
                FreeLibrary(m_dll);
        }

        bool Init()
        {
            m_dll = LoadLibraryW(L"dstorage.dll");
            if (m_dll == nullptr)
            {
                LOG_GPU(WARN, "DirectStorage: dstorage.dll could not be loaded (error %lu); /mods/ files are read directly", GetLastError());
                return false;
            }
            using GetFactory = HRESULT(WINAPI*)(REFIID, void**);
            const auto get_factory = reinterpret_cast<GetFactory>(reinterpret_cast<void*>(GetProcAddress(m_dll, "DStorageGetFactory")));
            HRESULT hr = get_factory != nullptr ? get_factory(IID_PPV_ARGS(&m_factory)) : E_NOINTERFACE;
            if (FAILED(hr))
            {
                LOG_GPU(WARN, "DirectStorage: DStorageGetFactory failed (0x%08lX)", static_cast<unsigned long>(hr));
                return false;
            }
            DSTORAGE_QUEUE_DESC desc = {};
            desc.SourceType = DSTORAGE_REQUEST_SOURCE_FILE;
            desc.Capacity = DSTORAGE_MAX_QUEUE_CAPACITY;
            desc.Priority = DSTORAGE_PRIORITY_NORMAL;
            desc.Name = "mods texture reads";
            desc.Device = nullptr; // memory destinations only
            hr = m_factory->CreateQueue(&desc, IID_PPV_ARGS(&m_queue));
            if (SUCCEEDED(hr))
                hr = m_factory->CreateStatusArray(kSlots, "mods texture reads", IID_PPV_ARGS(&m_status));
            if (FAILED(hr))
            {
                LOG_GPU(WARN, "DirectStorage: the queue could not be made (0x%08lX)", static_cast<unsigned long>(hr));
                return false;
            }
            m_slots.resize(kSlots);
            LOG_GPU(INFO, "DirectStorage: file reads for /mods/ through a DirectStorage queue (%u reads in flight at most)", kSlots);
            return true;
        }

        uint64_t Read(const std::filesystem::path& path, uint64_t offset, uint32_t bytes, void* dest) override
        {
            uint32_t slot = kSlots;
            for (uint32_t k = 0; k < kSlots && slot == kSlots; k++)
                if (!m_slots[(m_cursor + k) % kSlots].busy)
                    slot = (m_cursor + k) % kSlots;
            if (slot == kSlots)
                return 0; // all in flight: the caller reads the file itself
            m_cursor = (slot + 1) % kSlots;
            ComPtr<IDStorageFile> file;
            const HRESULT hr = m_factory->OpenFile(path.c_str(), IID_PPV_ARGS(&file));
            if (FAILED(hr))
            {
                LOG_GPU(WARN, "DirectStorage: %s could not be opened (0x%08lX)", path.string().c_str(), static_cast<unsigned long>(hr));
                return 0;
            }
            DSTORAGE_REQUEST request = {};
            request.Options.SourceType = DSTORAGE_REQUEST_SOURCE_FILE;
            request.Options.DestinationType = DSTORAGE_REQUEST_DESTINATION_MEMORY;
            request.Options.CompressionFormat = DSTORAGE_COMPRESSION_FORMAT_NONE;
            request.Source.File.Source = file.Get();
            request.Source.File.Offset = offset;
            request.Source.File.Size = bytes;
            request.Destination.Memory.Buffer = dest;
            request.Destination.Memory.Size = bytes;
            m_queue->EnqueueRequest(&request);
            m_queue->EnqueueStatus(m_status.Get(), slot);
            Slot& s = m_slots[slot];
            s.busy = true;
            s.file = std::move(file);
            s.ticket = m_next++;
            m_tickets[s.ticket] = slot;
            return s.ticket;
        }

        void Submit() override { m_queue->Submit(); }

        State Poll(uint64_t ticket) override
        {
            const auto it = m_tickets.find(ticket);
            if (it == m_tickets.end())
                return State::Failed;
            const uint32_t slot = it->second;
            if (!m_status->IsComplete(slot))
                return State::Pending;
            const HRESULT hr = m_status->GetHResult(slot);
            Slot& s = m_slots[slot];
            s.file->Close();
            s.file.Reset();
            s.busy = false;
            m_tickets.erase(it);
            if (FAILED(hr))
            {
                LOG_GPU(WARN, "DirectStorage: a read failed (0x%08lX)", static_cast<unsigned long>(hr));
                return State::Failed;
            }
            return State::Done;
        }

        const char* Name() const override { return "DirectStorage"; }

    private:
        struct Slot
        {
            ComPtr<IDStorageFile> file; // open until the read completes
            uint64_t ticket = 0;
            bool busy = false;
        };
        HMODULE m_dll = nullptr;
        ComPtr<IDStorageFactory> m_factory;
        ComPtr<IDStorageQueue> m_queue;
        ComPtr<IDStorageStatusArray> m_status;
        std::vector<Slot> m_slots;
        std::unordered_map<uint64_t, uint32_t> m_tickets;
        uint32_t m_cursor = 0;
        uint64_t m_next = 1;
    };
}

std::unique_ptr<Rhi::FileStreamer> Rhi::D3D12::CreateDirectStorageStreamer()
{
    auto streamer = std::make_unique<DirectStorageStreamer>();
    if (!streamer->Init())
        return nullptr;
    return streamer;
}
#else
std::unique_ptr<Rhi::FileStreamer> Rhi::D3D12::CreateDirectStorageStreamer()
{
    LOG_GPU(INFO, "DirectStorage: not in this build (run tools/fetch_sdks.py); /mods/ files are read directly");
    return nullptr;
}
#endif
