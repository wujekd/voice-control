#include "ExportFile.h"
#include "FFmpeg.h"
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

int main(int argc, char** argv) try {
    vc::ExportFile temporary(fs::temp_directory_path() / "unused.wav");
    const auto dir = temporary.scratch().parent_path();
    const auto target = dir / "creator's recording.wav";
    {
        vc::ExportFile file(target);
        std::ofstream(file.staged()) << "old";
        file.publish(false);
    }
    {
        vc::ExportFile file(target);
        std::ofstream(file.staged()) << "new content";
        bool refused = false;
        try { file.publish(false); } catch (const std::system_error&) { refused = true; }
        check(refused && fs::file_size(target) == 3, "Overwrote unconfirmed destination");
        file.publish(true);
    }
    {
        vc::ExportFile file(target);
        std::ofstream(file.staged()) << "partial";
    }
    check(fs::file_size(target) == 11, "Failed render changed destination");
    if (argc == 1) return 0;
    check(argc == 3, "Expected ffmpeg path and video fixture");
    vc::FFmpeg ffmpeg(argv[1]);
    const auto decoded = dir / "decoded.wav";
    ffmpeg.extractAudio(argv[2], target.string());
    for (const auto* ext : {"mp3","m4a","flac","opus","ogg","aac","aiff","aif"}) {
        const auto out = dir / (std::string("test.") + ext);
        ffmpeg.encodeAudio(target.string(), out.string());
        ffmpeg.extractAudio(out.string(), decoded.string());
        check(fs::file_size(decoded) > 10000, "Audio roundtrip failed");
    }
    for (const auto* ext : {"webm","mkv","mp4"}) {
        const auto out = dir / (std::string("test.") + ext);
        ffmpeg.remux(argv[2], target.string(), out.string(), out.extension() == ".mp4");
        ffmpeg.extractAudio(out.string(), decoded.string());
        check(fs::file_size(decoded) > 10000, "Video roundtrip failed");
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
