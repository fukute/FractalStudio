// MSVC には unistd.h が無い。C コアはコア数を数える sysconf のためだけに
// 読み込んでいて、その sysconf は fc_port.h で Win32 に写してある。
#pragma once
