#pragma once

class ScreenSpaceSelector
{
public:
    /// constructor remembers currently active mesh and point objects from the scene
    ScreenSpaceSelector();

    /// finds primitives under set pixels of the mask, considering only remembered objects
    void findUnderPixelMask( const MR::BitSet& selectedPixels, bool selectVisibleOnly, bool selectBackFaces );

    /// finds primitive under given pixel, considering only remembered objects
    void findUnderCursor();

    /// finds all primitives in remembered objects
    void findAll();

    /// modifies selection of the remembered objects. The type of modification depends on
    /// modifiers (ctrl/shift keys), final selection can be:
    ///          0: found primitives
    ///      shift: (current selection) minus (found primitives)
    ///       ctrl: (current selection) union (found primitives)
    /// shift+ctrl: (current selection) xor (found primitives)
    void selectPrimitivesWithUndo( const std::string& undoName, int modifiers );
private:
    template <typename T>
    MR::TaggedBitSet<T> apply_( const MR::TaggedBitSet<T>& currSel, MR::TaggedBitSet<T> update, int modifiers ) const;
private:
    std::vector<std::shared_ptr<MR::ObjectMesh>> meshObjs_;
    std::vector<std::shared_ptr<MR::ObjectPoints>> cloudObjs_;

    std::vector<MR::FaceBitSet> faceSelections_;
    std::vector<MR::VertBitSet> pointSelections_;
};
