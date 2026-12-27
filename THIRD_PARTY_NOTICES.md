# Third-party notices and licenses

This file records third-party attributions and license terms for source
files contained in the RetroCD repository. The GPL-3.0-or-later grant
applies to original RetroCD code, not to independent third-party works.
The original third-party copyright and license statements must be kept.

## 1. zlib (version 1.2.13)

- Files: `THIRD_PARTY/ZLIB/*`
- Authors: Jean-loup Gailly and Mark Adler
- Copyright: (C) 1995-2022 Jean-loup Gailly and Mark Adler
- License: zlib License (SPDX: `Zlib`)
- Upstream: https://zlib.net/
- Source license notice: `THIRD_PARTY/ZLIB/zlib.h`

```text
/* zlib.h -- interface of the 'zlib' general purpose compression library
  version 1.2.13, October 13th, 2022

  Copyright (C) 1995-2022 Jean-loup Gailly and Mark Adler

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.

  Jean-loup Gailly        Mark Adler
  jloup@gzip.org          madler@alumni.caltech.edu


  The data format used by the zlib library is described by RFCs (Request for
  Comments) 1950 to 1952 in the files http://tools.ietf.org/html/rfc1950
  (zlib format), rfc1951 (deflate format) and rfc1952 (gzip format).
*/
```

## 2. puff (version 2.3)

- Files: `THIRD_PARTY/PUFF.C`, `THIRD_PARTY/puff.h`
- Author: Mark Adler
- Copyright: (C) 2002-2013 Mark Adler
- License: zlib License (SPDX: `Zlib`)
- Upstream: https://www.zlib.net/puff.html
- Source license notice: `THIRD_PARTY/puff.h`

```text
/* puff.h
  Copyright (C) 2002-2013 Mark Adler, all rights reserved
  version 2.3, 21 Jan 2013

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the author be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.

  Mark Adler    madler@alumni.caltech.edu
 */
```

## 3. AES implementation (tiny-AES-c)

- Files: `THIRD_PARTY/aes.c`, `THIRD_PARTY/aes.h`
- Project attribution: tiny-AES-c by kokke and contributors
- License: The Unlicense (SPDX: `Unlicense`)
- Upstream: https://github.com/kokke/tiny-AES-c
- Upstream license file: https://github.com/kokke/tiny-AES-c/blob/master/unlicense.txt

The RetroCD AES source files do not contain the full license text in
their file headers. The upstream Unlicense is reproduced below.

```text
This is free and unencumbered software released into the public domain.

Anyone is free to copy, modify, publish, use, compile, sell, or
distribute this software, either in source code form or as a compiled
binary, for any purpose, commercial or non-commercial, and by any
means.

In jurisdictions that recognize copyright laws, the author or authors
of this software dedicate any and all copyright interest in the
software to the public domain. We make this dedication for the benefit
of the public at large and to the detriment of our heirs and
successors. We intend this dedication to be an overt act of
relinquishment in perpetuity of all present and future rights to this
software under copyright law.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
IN NO EVENT SHALL THE AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR
OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
OTHER DEALINGS IN THE SOFTWARE.

For more information, please refer to <http://unlicense.org/>
```

## 4. RIPEMD-160 implementation

- Files: `THIRD_PARTY/ripemd-160.c`, `THIRD_PARTY/ripemd-160.h`
- Author: Aleksey Kravchenko (RHash)
- Copyright: (c) 2009 Aleksey Kravchenko
- License: permissive 0BSD/BSD-style grant (the source-specific
  license text is reproduced exactly below)
- Upstream: https://github.com/rhash/RHash
- Source license notice: `THIRD_PARTY/ripemd-160.c`

```text
/* ripemd-160.c - an implementation of RIPEMD-160 Hash function
 * based on the original aritcle:
 * H. Dobbertin, A. Bosselaers, B. Preneel, RIPEMD-160: A strengthened version
 * of RIPEMD, Lecture Notes in Computer, 1996, V.1039, pp.71-82
 *
 * Copyright (c) 2009, Aleksey Kravchenko <rhash.admin@gmail.com>
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH
 * REGARD TO THIS SOFTWARE  INCLUDING ALL IMPLIED WARRANTIES OF  MERCHANTABILITY
 * AND FITNESS.  IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
 * INDIRECT,  OR CONSEQUENTIAL DAMAGES  OR ANY DAMAGES WHATSOEVER RESULTING FROM
 * LOSS OF USE,  DATA OR PROFITS,  WHETHER IN AN ACTION OF CONTRACT,  NEGLIGENCE
 * OR OTHER TORTIOUS ACTION,  ARISING OUT OF  OR IN CONNECTION  WITH THE USE  OR
 * PERFORMANCE OF THIS SOFTWARE.
 */
```
