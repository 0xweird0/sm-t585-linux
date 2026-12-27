# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
# The video chip fails with VP9 (YouTube). Leave that to the processor.
export GST_PLUGIN_FEATURE_RANK=v4l2vp9dec:NONE
