#include "dlss5_slot.h"

#include <algorithm>
#include <system_error>

namespace Dlss5Slot
{
    Contents Scan(const std::filesystem::path& game_folder)
    {
        Contents c;
        c.folder = game_folder / "dlss5";
        std::error_code ec;
        for (std::filesystem::directory_iterator it(c.folder, ec), end; !ec && it != end; it.increment(ec))
        {
            if (!it->is_regular_file(ec))
                continue;
            File f;
            f.name = it->path().filename().string();
            f.size = uint64_t(it->file_size(ec));
            c.files.push_back(f);
        }
        std::sort(c.files.begin(), c.files.end(), [](const File& a, const File& b) { return a.name < b.name; });
        return c;
    }

    std::string Gate(bool enabled, const Contents& contents, const Rhi::RenderCaps& caps, bool dlss_known)
    {
        if (!enabled)
            return "Dlss5 = off";
        if (contents.files.empty())
            return "no files in " + contents.folder.string() + " (supply them from your own authorised NVIDIA SDK)";
        if (caps.vendor != Rhi::GpuVendor::Nvidia || !caps.Rtx50())
            return "needs a GeForce RTX 50 (this GPU: " + caps.adapter + ")";
        if (dlss_known && !caps.dlss)
            return "needs DLSS through Streamline (unavailable)";
        return "";
    }

    std::string Describe(const Contents& contents, bool enabled)
    {
        if (contents.files.empty())
            return "not supplied";
        return std::to_string(contents.files.size()) + (contents.files.size() == 1 ? " file" : " files") + (enabled ? ", on" : ", off");
    }
} // namespace Dlss5Slot
