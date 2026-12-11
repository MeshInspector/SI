#include "UIUtils.h"

#include "Utils/PlatformDepended.h"

#include "MRMesh/MRImageLoad.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRUIStyle.h"

#pragma warning( push )
#pragma warning( disable : 4251 )
#if __has_include( <lunasvg.h> )
#include <lunasvg.h>
#else
#if __has_include( <lunasvg/lunasvg.h> )
#include <lunasvg/lunasvg.h>
#endif
#endif
#pragma warning( pop )

#include <cmath>
#include <fstream>
#include <list>
#include <map>

namespace
{

// MR::Color builds from components only, while the cache keys the colour by its packed form
MR::Color sColorFromUInt32( const uint32_t color )
{
    return MR::Color(
        int( color & 0xFF ), int( ( color >> 8 ) & 0xFF ), int( ( color >> 16 ) & 0xFF ),
        int( ( color >> 24 ) & 0xFF ) );
}

} // namespace

namespace ImGuiHelpers
{

std::shared_ptr<MR::ImGuiImage> loadImGuiImage( const std::filesystem::path& file )
{
    auto image = MR::ImageLoad::fromAnySupportedFormat( file );
    if ( image )
    {
        auto imguiImage = std::make_shared<MR::ImGuiImage>();
        MR::MeshTexture texture;
        texture.pixels = image->pixels;
        texture.filter = MR::FilterType::Linear;
        texture.resolution = image->resolution;
        imguiImage->update( texture );
        return imguiImage;
    }
    Logs::error( "Texture loading error: {}, path: {}", image.error(), PathUtils::pathToString( file ) );
    return {};
}

class TextureCache
{
public:
    std::shared_ptr<MR::ImGuiImage> loadSVG( const std::filesystem::path& file, bool respectScaling )
    {
        if ( auto document = getSVGDocument( file ) )
        {
            size_t width = static_cast<size_t>( document->width() );
            size_t height = static_cast<size_t>( document->height() );

            if ( respectScaling )
            {
                width = static_cast<size_t>( width * MR::UI::scale() );
                height = static_cast<size_t>( height * MR::UI::scale() );
            }

            return loadSVG( file, width, height );
        }
        return nullptr;
    }

    // `color` of zero means the image keeps the colours of the file; anything else repaints it through
    // its own alpha as a mask. Repainted variants are cached as well: recolouring builds a new texture,
    // and a disabled button would otherwise upload one every frame.
    std::shared_ptr<MR::ImGuiImage> loadSVG(
        const std::filesystem::path& file, const size_t width, const size_t height, const uint32_t color = 0 )
    {
        // try to find cached texture and return it if found
        auto cachedIter = rasterizedCache_.find( file );
        if ( cachedIter != rasterizedCache_.end() )
        {
            for ( auto& cached : cachedIter->second )
            {
                if ( cached.width == width && cached.height == height && cached.color == color )
                    return cached.image;
            }
        }

        // ok, need to create new
        auto loadedImage = loadSVGImpl_( file, width, height );
        if ( loadedImage && color != 0 )
            loadedImage = composeSolidImageFromMask( loadedImage, sColorFromUInt32( color ), true );

        if ( !loadedImage )
            Logs::error( "couldn't load svg image {}x[{}:{}]", MR::utf8string( file ), width, height );

        // What came to nothing is kept as well: a file that is not there would otherwise be looked for,
        // and the failure written to the log, on every frame the icon is drawn. resetSVGCache forgets
        // these along with the rest, so an icon that arrives later is picked up
        auto& cachedLine = rasterizedCache_[file];
        cachedLine.push_front( { loadedImage, width, height, color } );

        // and drop exceeding cache time
        while ( cachedLine.size() > cacheDepth_ )
        {
            cachedLine.pop_back();
        }

        return loadedImage;
    }
    void reset()
    {
        rasterizedCache_.clear();
        svgCache_.clear();
    }

    std::optional<ImVec2> getSVGNativeSize( const std::filesystem::path& file )
    {
        if ( auto document = getSVGDocument( file ) )
        {
            return ImVec2{ static_cast<float>( document->width() ), static_cast<float>( document->height() ) };
        }
        return {};
    }
private:
    struct CachedImage
    {
        std::shared_ptr<MR::ImGuiImage> image;
        size_t width = 0;
        size_t height = 0;
        uint32_t color = 0;
    };

    std::map<std::filesystem::path, std::list<CachedImage>> rasterizedCache_;
    std::map<std::filesystem::path, std::shared_ptr<lunasvg::Document>> svgCache_;

    std::shared_ptr<MR::ImGuiImage> loadSVGImpl_(
        const std::filesystem::path& path, const size_t width = 0, const size_t height = 0,
        const MR::Color& background = MR::Color::transparent() )
    {
        if ( auto document = getSVGDocument( path ) )
        {
            size_t actualWidth = ( width > 0 ) ? width : static_cast<size_t>( document->width() );
            size_t actualHeight = ( height > 0 ) ? height : static_cast<size_t>( document->height() );

            if ( actualWidth > 0 && actualHeight > 0 )
                return prepareBitmap_( document, actualWidth, actualHeight, background.getUInt32() );
        }

        return nullptr;
    }

    std::shared_ptr<lunasvg::Document> getSVGDocument( const std::filesystem::path& path )
    {
        auto svgCacheIter = svgCache_.find( path );
        if ( svgCacheIter == svgCache_.end() )
        {
            // Reading from stream is copy-pasted from lunusvg but with std::filesystem::path.
            // Unfortunately they do not want to support post C++11 standards.
            // Thus they do not allow std::filesystem::path in the interface currently.
            std::ifstream fs;
            fs.open( path );
            if ( !fs.is_open() )
                return nullptr;
            std::string content;
            std::getline( fs, content, '\0' );
            fs.close();
            std::shared_ptr<lunasvg::Document> document = lunasvg::Document::loadFromData( content );

            if ( document )
            {
                auto result = svgCache_.emplace( path, std::move( document ) );
                if ( result.second )
                    svgCacheIter = result.first;
                else
                {
                    Logs::error( "cannot cache SVG image {}", MR::utf8string( path ) );
                    return nullptr;
                }
            }
            else
            {
                Logs::error( "cannot load SVG texture {}", MR::utf8string( path ) );
                return nullptr;
            }
        }

        return svgCacheIter->second;
    }

    std::shared_ptr<MR::ImGuiImage> prepareBitmap_(
        std::shared_ptr<lunasvg::Document>& document, const size_t width, const size_t height,
        const uint32_t background )
    {
        std::shared_ptr<MR::ImGuiImage> image;
        if ( document )
        {
            if ( auto bitmap = document->renderToBitmap( (int)width, (int)height, background ); bitmap.valid() )
            {
                bitmap.convertToRGBA();
                MR::MeshTexture texture;

                const int w = bitmap.width();
                const int h = bitmap.height();
                const int s = bitmap.stride();
                uint8_t* const data = bitmap.data();

                texture.pixels.reserve( w * h );

                for ( int i = 0; i < h; ++i )
                {
                    uint8_t* p = data + ( h - i - 1 ) * s;
                    // [todo] seems, copying whole line (memcpy(&texture.pixels[i*w], p , i*w*4  ) ) would be more
                    // efficient
                    for ( int j = 0; j < w; ++j )
                    {
                        texture.pixels.emplace_back( *p, *( p + 1 ), *( p + 2 ), *( p + 3 ) );
                        p += 4;
                    }
                }
                texture.resolution.x = w;
                texture.resolution.y = h;
                image = std::make_shared<MR::ImGuiImage>();
                image->update( texture );
            }
        }

        return image;
    }

    // a file may live in the cache in several sizes and, since the recolouring, in several colours too
    const size_t cacheDepth_ = 6;
};
static TextureCache texCache;

std::shared_ptr<MR::ImGuiImage> loadSVG( const std::filesystem::path& file, const size_t width, const size_t height )
{
    return texCache.loadSVG( file, width, height );
}

std::shared_ptr<MR::ImGuiImage> loadSVG( const std::filesystem::path& file, bool respectScaling /* = true*/ )
{
    return texCache.loadSVG( file, respectScaling );
}

std::optional<ImVec2> getSVGNativeSize( const std::filesystem::path& file )
{
    return texCache.getSVGNativeSize( file );
}

void resetSVGCache()
{
    texCache.reset();
}

std::filesystem::path getSvgFileByNameFromResource( const std::filesystem::path& file )
{
    // try find overrided svg
    std::error_code ec;

    const auto userFile = Utils::Platform::userResourceDir() / u8"svg" / file.filename();
    if ( std::filesystem::exists( userFile, ec ) )
        return userFile;

    // return defautl file path from default path
    const auto defaultFile = Utils::Platform::resourceDir() / u8"resource" / u8"svg" / file.filename();
    return defaultFile;
}

std::filesystem::path getPngFileByNameFromResource( const std::filesystem::path& file )
{
    // the whole path under the folder, not the file name alone: the pictures of one widget keep a folder of their own
    return Utils::Platform::resourceDir() / u8"resource" / u8"png" / file;
}

std::shared_ptr<MR::ImGuiImage> composeSolidImageFromMask(
    const std::filesystem::path& fileWithMask, const MR::Color& color )
{
    // loading image from which we will take alfa-channel as mask
    auto image = MR::ImageLoad::fromAnySupportedFormat( fileWithMask );
    if ( image )
    {
        for ( auto& pixel : image->pixels )
        {
            pixel.r = color.r;
            pixel.g = color.g;
            pixel.b = color.b;
        }

        auto imguiImage = std::make_shared<MR::ImGuiImage>();
        MR::MeshTexture texture;
        texture.pixels = image->pixels;
        texture.filter = MR::FilterType::Linear;
        texture.resolution = image->resolution;
        imguiImage->update( texture );
        return imguiImage;
    }
    Logs::error( "Texture loading error: {}, path: {}", image.error(), MR::utf8string( fileWithMask ) );
    return {};
}

std::shared_ptr<MR::ImGuiImage> composeSolidImageFromMask(
    const std::shared_ptr<MR::ImGuiImage> source, const MR::Color& color, const bool changeSourceAlpha )
{
    if ( source )
    {
        MR::MeshTexture texture;
        texture.filter = MR::FilterType::Linear;
        texture.resolution = source->getMeshTexture().resolution;
        texture.pixels.reserve( source->getImageWidth() * source->getImageHeight() );

        for ( auto& pixel : source->getMeshTexture().pixels )
        {
            // The mask keeps its own alpha, the colour only scales it. Replacing the alpha outright
            // would make every antialiased edge pixel fully opaque and turn a dense icon into a blob.
            auto alpha = pixel.a;
            if ( changeSourceAlpha )
                alpha = uint8_t( ( int( alpha ) * int( color.a ) + 127 ) / 255 );
            texture.pixels.emplace_back( color.r, color.g, color.b, alpha );
        }

        auto imguiImage = std::make_shared<MR::ImGuiImage>();

        imguiImage->update( texture );
        return imguiImage;
    }
    Logs::error( "composeSolidImageFromMask: texture loading error, empty source" );
    return {};
}

std::shared_ptr<MR::ImGuiImage> loadIconSVG(
    const std::filesystem::path& iconName, const ImVec2& iconSize, const std::optional<MR::Color>& color )
{
    return texCache.loadSVG(
        getSvgFileByNameFromResource( iconName ), size_t( std::round( iconSize.x ) ),
        size_t( std::round( iconSize.y ) ), color ? color->getUInt32() : 0 );
}

} // namespace ImGuiHelpers
