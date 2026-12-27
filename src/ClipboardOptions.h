#pragma once

struct ClipboardOptions {
  bool enabled = false;
  bool persistent = false;
  bool directPaste = false;
  bool deduplicate = true;
  int limit = 100;
  int imageMiB = 200;
  int days = 7;
};
