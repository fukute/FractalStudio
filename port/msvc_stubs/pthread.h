// MSVC には pthread.h が無い。C コアが使う 3 つの関数は fc_port.h で Win32 に
// 写してあるので、ここは空でよい。インクルードの行を消さずに済ませるための置き石。
#pragma once
