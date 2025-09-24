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

import os
import sys
import struct
import argparse

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import padding
from cryptography.hazmat.primitives.serialization import load_pem_private_key
from cryptography.hazmat.backends import default_backend

from OpenSSL import crypto
from ota_image_generator import printOTADescriptorImageStruct \
    , generateOTADescriptorImage
from util import validateFilePath \
    , getFileSize \
    , toLitteEndianByte \
    , format32BitHexStr \
    , extractFileName

HEX_START = "0x4000"



def printFactoryImageStruct(processedImagePath, trailerSize, numLinesImageContent, descripFixedSize):
    """
    print structure of factory image

    :param processedImagePath: path of processed image
    :param trailerSize: size of trailer in bytes
    :param numLinesImageContent: number of lines of image content to output
    :param descripFixedSize: fixed size in bytes for storing signature type description
    :return:
    """

    cuttingLine = "--------"
    subCuttingLine = "-----"

    # print magic code
    with open(processedImagePath, "rb") as f:
        print(cuttingLine + subCuttingLine + "Magic Code" + subCuttingLine + cuttingLine)
        byte = f.read(8)
        print(byte)

    # print [ota_descriptor + image content]
    printOTADescriptorImageStruct(processedImagePath, numLinesImageContent, 8)

    # print trailer
    #fSize = getFileSize(processedImagePath)
    f = open(processedImagePath, "rb")
    #f.seek(fSize - trailerSize)

    print(cuttingLine + cuttingLine + "Trailer" + cuttingLine + cuttingLine)

    try:
        print(subCuttingLine + " signature type " + subCuttingLine)
        byte = f.read(descripFixedSize)
        print(byte)

        print(subCuttingLine + " signature size " + subCuttingLine)
        byte = f.read(4)
        print(format32BitHexStr(hex(struct.unpack('<I', byte)[0])))

        byte = f.read()
        print(subCuttingLine + " signature " + subCuttingLine)
        print(byte)

    finally:
        f.close()


def parseCMDParam():
    """
    parse required params from command line.

    raise exception if these parameters are not provided by user.

    :return: input image path, private key path and bootloader hex file path
    """

    progName = sys.argv[0]

    progName = extractFileName(progName)

    format = "python " + progName + " [-h] -b binary_path -k private_key_path -x bootloader_hex_file_path"

    example1 = "\t get help: \n" + "\t\tpython " + progName + " -h"

    example2 = "\t use inputImage.bin, private_key.pem , aws_bootloader.X.production.hex as parameter : \n" \
               + "\t\tpython " + progName + " -b inputImage.bin -k private_key.pem -x aws_bootloader.X.production.hex"

    usageMsg = format + "\n\n" + "example usages:" + "\n" + example1 + "\n" + example2

    parser = argparse.ArgumentParser(usage=usageMsg)

    parser.add_argument('-b', required=True, help=" path of input binary image ")
    parser.add_argument('-k', required=True, help=" path of the private key used to sign the image ")
    parser.add_argument('-x', required=True, help=" path of the bootloader hex file ")

    args = vars(parser.parse_args())

    inputImagePath = args["b"]

    privateKeyPath = args["k"]

    bootloaderHexPath = args["x"]

    return inputImagePath, privateKeyPath, bootloaderHexPath



def getSignitureLocally(pathOfImageToSign, privateKeyPath, digestMethod):
    """
    sign the given image by using openssl

    :param pathOfImageToSign:
    :param privateKeyPath:
    :param digestMethod:
    :return:
    """
    
    from cryptography.hazmat.primitives.serialization import load_pem_private_key
    
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec

    with open(privateKeyPath, "rb") as f:
        key = load_pem_private_key(f.read(), password=None, backend=default_backend())

    print(type(key))
    print(key.curve.name if hasattr(key, "curve") else "Not EC")


    # Load private key
    with open(privateKeyPath, "rb") as key_file:
        private_key = load_pem_private_key(key_file.read(), password=None, backend=default_backend())

    # Data to sign
    # data = b"message to sign"

    with open(pathOfImageToSign, "rb") as f:
        imageBuffer = f.read()

    # Sign the data
    signature = private_key.sign(
        imageBuffer,
        #padding.PKCS1v15(),
        #hashes.SHA256(),
        ec.ECDSA(hashes.SHA256())
    )

    print(signature)
    return signature


def getTrailer(signature, sigTypeDescrip, descripFixedSize, sigFixedSize):
    """
    create a trailer which has the following format
    [a + b + c], where

    a = signature type description
    (Use fixed size to store it. Use zero to fill up the rest if description size is smaller than fixed size)

    b = size of signature
    (converted into hexadecimal representation in 32 bits in little endian format)

    c = signature
    (Used fixed size to store it. Use zero to fill up the rest if signature size is smaller than fixed size)

    :param signature:
    :param sigTypeDescrip: signature type description
    :param descripFixedSize: fixed size in bytes for storing signature type description
    :param sigFixedSize: fixed size in bytes for storing signature
    :return:
    """
    trailer = bytearray()

    # append signature type description  to fixed
    sigTypeDescrip = bytearray(source=sigTypeDescrip, encoding="utf-8")
    typeDescripSize = len(sigTypeDescrip)
    if typeDescripSize > descripFixedSize:
        raise Exception("Signature type description exceeded allowed size! Description size: " + sigTypeDescrip
                        + ". Allowed maximum size: " + descripFixedSize
                        + ". Description given: " + sigTypeDescrip)

    padSize = descripFixedSize - typeDescripSize
    pad = bytearray(padSize)
    trailer.extend(sigTypeDescrip)
    trailer.extend(pad)

    # append signature size as a 4-byte filed in little endian format
    sigSize = len(signature)
    
    sigSizeFiled = hex(sigSize)
    sigSizeFiled = format32BitHexStr(sigSizeFiled)
    print ("Signature Size = " + str(sigSizeFiled))
    sigSizeFiled = toLitteEndianByte(sigSizeFiled)
    
    trailer.extend(sigSizeFiled)

    # append signature
    if len(signature) > sigFixedSize:
        raise Exception("Signature size  exceeded allowed size! signature size: " + sigSize
                        + ". Allowed maximum size: " + sigFixedSize)
    padSize = sigFixedSize - sigSize
    pad = bytearray(padSize)
    trailer.extend(signature)
    trailer.extend(pad)

    return trailer


def appendTrailer(fileSize,inputImagePath, inputImagePath2, trailer, outputPath):
    """
    append trailer to the given image

    :param inputImagePath:
    :param trailer:
    :param outputPath:
    :return:
    """
    pad = bytearray(24)

    with open(inputImagePath, "rb") as f:
        inputContent = f.read()

    with open(inputImagePath2, "rb") as f:
        inputContent2 = f.read()


    
	
    with open(outputPath, "wb") as f:
        f.write(inputContent2)
        f.write(inputContent)
        f.write(pad) 
        f.write(trailer)
        f.write(fileSize.to_bytes(4,byteorder='little'))
        f.write(fileSize.to_bytes(4,byteorder='little'))
        f.write(fileSize.to_bytes(4,byteorder='little'))	





def addFactoryMagicCode(inputImagePath, outputPath):
    """
    add 8-byte magic code
    :param inputImagePath:
    :param outputPath:
    :return:
    """
    #with open(inputImagePath, "rb") as f:
    #    inputContent = f.read()

    magicCode = bytearray("@AFRTOS".encode('ASCII'))

    # end byte is 0xFC
    endByte = bytearray.fromhex("FC")

    magicCode.extend(endByte)

    

    with open(outputPath, "wb") as f:
        f.write(magicCode)
        #f.write(inputContent)


def convertToUnifiedHex(inputImagePath, outputPath, bootLoaderHexPath):
    """
    convert given image into intel hex format.
    Newly generated file will be saved at outputPath.

    :param inputImagePath:
    :param outputPath:
    :param bootLoaderHexPath
    :return:
    """
    temp_hex = "temp.hex"
    cmd_convert = "srec_cat " + inputImagePath + " -binary -offset " + HEX_START + " -o " + temp_hex + " -Intel "
    os.system(cmd_convert)

    cmd_unify = "srec_cat " + temp_hex + " -intel " + bootLoaderHexPath + " -intel -o " + outputPath + " -intel"
    os.system(cmd_unify)

    os.remove(temp_hex)


def alignFileSize(filePath,outputFilePath):
    alignSize = 524288-16384-8192

    # make sure the size is multiple of alignSize
    fileSize = getFileSize(filePath)
    if fileSize != alignSize:
        with open(filePath, "rb") as f:
            content = f.read()
            content = bytearray(content)
            pad = bytearray(alignSize - (fileSize))
            content.extend(pad)
            print("padSize: ", alignSize - (fileSize))
        with open(outputFilePath, "wb") as f:
            f.write(content)


def generateFactoryImage(signature, otaImagePath, bootloaderHexPath):
    # add factory magic code
    factoryImagePath = otaImagePath.replace(".bin", ".initial.bin")
    print("\nAdding magic code to " + factoryImagePath + "  ...\n")
    addFactoryMagicCode(inputImagePath=otaImagePath, outputPath=factoryImagePath)
    fileSize = getFileSize(otaImagePath)
    factoryImagePath2 = otaImagePath.replace(".bin", ".modified.bin")
    # align the file size before attaching trailer
    alignFileSize(otaImagePath,factoryImagePath2)

    typeStr = "sig-sha256-ecdsa"
    descripFixedSize = 32  # signature description is fixed to 32 bytes, will use zeroes to fill up the rest
    sigFixedSize = 384 # signature field is fixed to 384 bytes, will use zeroes to fill up the rest
    trailer = getTrailer(signature, typeStr, descripFixedSize, sigFixedSize)

    # append trailer to ota image
    print("\nAppending trailer to image " + factoryImagePath + " ..." + str(fileSize))
    appendTrailer(fileSize,inputImagePath=factoryImagePath, inputImagePath2=factoryImagePath2,trailer=trailer, outputPath=factoryImagePath)
    print("\nTrailer appended! factory image generated at " + factoryImagePath)

    # print structure
    print("\nStructure of factory image : " + factoryImagePath
          + "\n[magic_code + ota_descriptor + image_content + trailer]:\n")
    #printFactoryImageStruct(processedImagePath=factoryImagePath, trailerSize=len(trailer), numLinesImageContent=10,
                            #descripFixedSize=descripFixedSize)

    # convert factory image into hex format
    print("\nConverting factory image " + factoryImagePath + " into hex format ....\n")
    hexFilePath = factoryImagePath.replace("initial.bin", "factory.unified.hex")
    convertToUnifiedHex(inputImagePath=factoryImagePath, outputPath=hexFilePath, bootLoaderHexPath=bootloaderHexPath)
    print("\nHex file is generated at " + hexFilePath)

    print("\nHex file info:")
    os.system("srec_info " + hexFilePath + " -Intel ")


if __name__ == "__main__":
    inputImagePath, privateKeyPath, bootloaderHexPath = parseCMDParam()

    # verify parameter
    validateFilePath(inputImagePath)
    validateFilePath(privateKeyPath)
    validateFilePath(bootloaderHexPath)

    # sign the ota image
    digestMethod = "sha256"  # use "sha256" method
    signature = getSignitureLocally(inputImagePath, privateKeyPath, digestMethod)

    generateFactoryImage(signature, inputImagePath, bootloaderHexPath)
