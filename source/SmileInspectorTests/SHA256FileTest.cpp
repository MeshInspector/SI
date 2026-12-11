#include "Utils/sha256utils.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <gtest/gtest.h>

#include <fstream>

TEST( SmileInspectorTests_SHA256File, Test )
{
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path file = tmpFolder / "file_to_make_hash_of.bin";
    std::ofstream ofs( file, std::ios::out | std::ios::binary );

    const char sample[] = { '\x10', '\x0', '\x25', '\x77', '\x88', '\xAB', '\xCD', '\xFF' };

    for ( int i = 0; i < 1000; ++i )
    {
        ofs.write( sample, sizeof( sample ) );
    }

    ofs.flush();
    ofs.close();

    const std::optional<std::string> mayBeHash = getSHA256File( file );
    ASSERT_TRUE( mayBeHash.has_value() );

    const std::string& hash = mayBeHash.value();

    // Prepared externally for generated file.
    const std::string expectedHash = "7f9af17924a4a21dc22f8a93fc041c6c4ea4cf5504c9e15fde7d211940676ff3";
    ASSERT_EQ( hash.compare( expectedHash ), 0 );
}

TEST( SmileInspectorTests_SHA256VectorOfBytes, Test )
{
    std::vector<std::byte> data = { (std::byte)1, (std::byte)2, (std::byte)3, (std::byte)4, (std::byte)5 };
    const std::optional<std::string> mayBeHash = calculateSHA256( data );
    ASSERT_TRUE( mayBeHash.has_value() );

    const std::string& hash = mayBeHash.value();

    const std::string expectedHash = "74f81fe167d99b4cb41d6d0ccda82278caee9f3e2f25d5e5a3936ff3dcec60d0";
    ASSERT_EQ( hash.compare( expectedHash ), 0 );
}
