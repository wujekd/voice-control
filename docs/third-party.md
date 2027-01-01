# Voice Control third-party software

Voice Control invokes FFmpeg 7.1.6 as a separate program. This build uses
FFmpeg under LGPL 2.1 or later, LAME 3.100 under the LGPL and Opus 1.5.2
under its BSD license. Their license texts and the build script are in
Contents/Resources/notices. The matching media-source.tar.gz archive
accompanies the distribution. Extract it under build/media in a working
directory, copy build-media.sh into scripts at the root of that directory,
then run bash scripts/build-media.sh with Xcode command line tools and
pkg-config installed. The archives contain the original copyright notices.
You may modify and redistribute these components under their respective
licenses, including reverse engineering for debugging such modifications.

DeepFilterNet v0.5.6 includes local C API parameter and Cargo lockfile
changes. See DeepFilterNet.txt for the MIT notice. The denoising model is
DeepFilterNet3 from https://github.com/Rikorose/DeepFilterNet.

Voice Control uses JUCE 8.0.13. See JUCE.md for framework licensing details.
