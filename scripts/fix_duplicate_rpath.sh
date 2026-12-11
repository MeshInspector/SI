#!/bin/bash
set -eo pipefail

FILE=$1

RPATH="@executable_path/../libs/"

FILE_IS_MODIFIED=0
while [ $(otool -l $FILE | grep "path $RPATH (offset" | wc -l) -gt 1 ] ; do
    install_name_tool -delete_rpath "$RPATH" $FILE
    FILE_IS_MODIFIED=1
done
if [ $FILE_IS_MODIFIED -eq 1 ] ; then
    codesign --force --deep --preserve-metadata=entitlements,requirements,flags,runtime --sign - $FILE
fi
