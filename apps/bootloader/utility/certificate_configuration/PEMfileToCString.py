"""
Copyright (C) 2019-2025, Microchip Technology Inc., and its subsidiaries. All rights reserved.

The software and documentation is provided by microchip and its contributors
"as is" and any express, implied or statutory warranties, including, but not
limited to, the implied warranties of merchantability, fitness for a particular
purpose and non-infringement of third party intellectual property rights are
disclaimed to the fullest extent permitted by law. In no event shall microchip
or its contributors be liable for any direct, indirect, incidental, special,
exemplary, or consequential damages (including, but not limited to, procurement
of substitute goods or services; loss of use, data, or profits; or business
interruption) however caused and on any theory of liability, whether in contract,
strict liability, or tort (including negligence or otherwise) arising in any way
out of the use of the software and documentation, even if advised of the
possibility of such damage.

Except as expressly permitted hereunder and subject to the applicable license terms
for any third-party software incorporated in the software and any applicable open
source software license terms, no license or other rights, whether express or
implied, are granted under any patent or other intellectual property rights of
Microchip or any third party.
"""

#!/usr/bin/env python3
import sys
import os

def pem_to_c_lines(input_file):
    """Print PEM file as C string literals with backslashes, except last line."""
    with open(input_file, "r", encoding="utf-8", errors="ignore") as f:
        lines = [line.rstrip("\n") for line in f]

    for i, line in enumerate(lines):
        if i == len(lines) - 1:
            # last line → no backslash and \n
            print(f"\"{line}\"")
        else:
            print(f"\"{line}\\n\"\\")  # with backslash

def main():
    if len(sys.argv) != 2:
        print(f"Usage: {sys.argv[0]} <pem_or_crt_file>")
        sys.exit(1)

    pem_file = sys.argv[1]

    if not os.path.isfile(pem_file):
        print(f"Error: File '{pem_file}' not found.")
        sys.exit(1)

    pem_to_c_lines(pem_file)

if __name__ == "__main__":
    main()
