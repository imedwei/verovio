/////////////////////////////////////////////////////////////////////////////
// Name:        syl.cpp
// Author:      Laurent Pugin
// Created:     2014
// Copyright (c) Authors and others. All rights reserved.
/////////////////////////////////////////////////////////////////////////////

#include "syl.h"

//----------------------------------------------------------------------------

#include <cassert>

//----------------------------------------------------------------------------

#include "doc.h"
#include "editorial.h"
#include "functor.h"
#include "measure.h"
#include "note.h"
#include "smufl.h"
#include "staff.h"
#include "text.h"
#include "textelement.h"
#include "verse.h"
#include "vrv.h"
#include "zone.h"

//----------------------------------------------------------------------------

#include "MidiFile.h"

namespace vrv {

//----------------------------------------------------------------------------
// Syl
//----------------------------------------------------------------------------

static const ClassRegistrar<Syl> s_factory("syl", SYL);

Syl::Syl()
    : LayerElement(SYL)
    , TextListInterface()
    , OffsetInterface()
    , TimeSpanningInterface()
    , AttLang()
    , AttTypography()
    , AttSylLog()
{
    this->RegisterInterface(OffsetInterface::GetAttClasses(), OffsetInterface::IsInterface());
    this->RegisterInterface(TimeSpanningInterface::GetAttClasses(), TimeSpanningInterface::IsInterface());
    this->RegisterAttClass(ATT_LANG);
    this->RegisterAttClass(ATT_TYPOGRAPHY);
    this->RegisterAttClass(ATT_SYLLOG);

    this->Reset();
}

Syl::~Syl() {}

void Syl::Reset()
{
    LayerElement::Reset();
    OffsetInterface::Reset();
    TimeSpanningInterface::Reset();
    this->ResetLang();
    this->ResetTypography();
    this->ResetSylLog();

    m_drawingVerseN = 1;
    m_drawingVersePlace = STAFFREL_below;
    m_nextWordSyl = NULL;
    m_isMelisma = false;
}

bool Syl::IsSupportedChild(ClassId classId)
{
    static const std::vector<ClassId> supported{ REND, TEXT };

    if (std::find(supported.begin(), supported.end(), classId) != supported.end()) {
        return true;
    }
    else if (Object::IsEditorialElement(classId)) {
        return true;
    }
    else {
        return false;
    }
}

int Syl::CalcHyphenLength(Doc *doc, int staffSize)
{
    FontInfo *lyricFont = doc->GetDrawingLyricFont(staffSize);
    int dashLength = doc->GetTextGlyphWidth(L'-', lyricFont, false);

    Syl::AdjustToLyricSize(doc, dashLength);

    return dashLength;
}

int Syl::CalcConnectorSpacing(Doc *doc, int staffSize)
{
    assert(doc);

    sylLog_WORDPOS pos = this->GetWordpos();
    sylLog_CON con = this->GetCon();

    int spacing = 0;

    // We have a word connector - the space have to be wide enough
    if ((pos == sylLog_WORDPOS_i) || (pos == sylLog_WORDPOS_m)) {
        spacing = 2 * this->CalcHyphenLength(doc, staffSize);
    }
    // Elision
    else if (con == sylLog_CON_b) {
        if (doc->GetOptions()->m_lyricElision.GetValue() == ELISION_unicode) {
            // Equivalent spacing with 0x230F
            spacing = doc->GetDrawingUnit(staffSize) * 2.2;
        }
        else {
            // Calculate the elision space with the current music font
            spacing = doc->GetGlyphAdvX(doc->GetOptions()->m_lyricElision.GetValue(), staffSize, false);
            Syl::AdjustToLyricSize(doc, spacing);
        }
    }
    // Spacing of words as set in the staff according to the staff and font sizes
    else {
        spacing = doc->GetDrawingUnit(staffSize) * doc->GetOptions()->m_lyricWordSpace.GetValue();
        Syl::AdjustToLyricSize(doc, spacing);
    }

    return spacing;
}

std::pair<int, int> Syl::CalcPunctuationWidths(Doc *doc, int staffSize) const
{
    assert(doc);

    static const std::u32string leading = U"\"'([{\u00A1\u00BF\u00AB\u2018\u201C";
    static const std::u32string trailing = U"\"')]}.,;:!?\u00BB\u2019\u201D\u2026";

    const std::u32string text = this->GetText();
    const size_t first = text.find_first_not_of(leading);
    const size_t last = text.find_last_not_of(trailing);
    // Nothing to ignore when there is only punctuation
    if ((first == std::u32string::npos) || (last == std::u32string::npos) || (first > last)) return { 0, 0 };

    const FontInfo *lyricFont = doc->GetDrawingLyricFont(staffSize);
    // A character the font does not have counts as text
    auto width = [doc, lyricFont](char32_t code) {
        return doc->GetResources().GetTextGlyph(code) ? doc->GetTextGlyphAdvX(code, lyricFont, false) : 0;
    };
    int before = 0;
    for (size_t i = 0; i < first; ++i) before += width(text.at(i));
    int after = 0;
    for (size_t i = last + 1; i < text.size(); ++i) after += width(text.at(i));

    return { before, after };
}

int Syl::GetDrawingWidth() const
{
    if (this->HasFacs()) {
        return FacsimileInterface::GetWidth();
    }
    return 0;
}

int Syl::GetDrawingHeight() const
{
    if (this->HasFacs()) {
        return FacsimileInterface::GetHeight();
    }
    return 0;
}

void Syl::AdjustToLyricSize(const Doc *doc, int &value)
{
    const OptionDbl &lyricSize = doc->GetOptions()->m_lyricSize;
    value *= lyricSize.GetValue() / lyricSize.GetDefault();
}

//----------------------------------------------------------------------------
// Functor methods
//----------------------------------------------------------------------------

FunctorCode Syl::Accept(Functor &functor)
{
    return functor.VisitSyl(this);
}

FunctorCode Syl::Accept(ConstFunctor &functor) const
{
    return functor.VisitSyl(this);
}

FunctorCode Syl::AcceptEnd(Functor &functor)
{
    return functor.VisitSylEnd(this);
}

FunctorCode Syl::AcceptEnd(ConstFunctor &functor) const
{
    return functor.VisitSylEnd(this);
}

bool Syl::CreateDefaultZone(Doc *doc)
{
    const int offsetUly = 100;
    const int offsetLrx = 100;
    const int offsetLry = 200;

    LayerElement *syllable = vrv_cast<LayerElement *>(this->GetFirstAncestor(SYLLABLE));
    if (syllable == NULL) { // Only do this for neume notation
        return false;
    }

    Zone *zone = new Zone();

    if (syllable->HasFacs()) {
        Zone *tempZone = syllable->GetZone();
        assert(tempZone);
        zone->SetUlx(tempZone->GetUlx());
        zone->SetUly(tempZone->GetUly() + offsetUly);
        zone->SetLrx(tempZone->GetLrx() + offsetLrx);
        zone->SetLry(tempZone->GetLry() + offsetLry);
    }
    else {
        int ulx, uly, lrx, lry;
        if (syllable->GenerateZoneBounds(&ulx, &uly, &lrx, &lry)) {
            if (ulx == 0 || uly == 0 || lrx == 0 || lry == 0) {
                LogWarning("Zero value when generating bbox from %s: (%d, %d, %d, %d)", syllable->GetID().c_str(), ulx,
                    uly, lrx, lry);
            }
            zone->SetUlx(ulx);
            zone->SetUly(uly + offsetUly);
            zone->SetLrx(lrx + offsetLrx);
            zone->SetLry(lry + offsetLry);
        }
        else {
            LogWarning("Failed to create zone for %s of type %s", this->GetID().c_str(), this->GetClassName().c_str());
            delete zone;
            return false;
        }
    }
    Object *surface = doc->GetFacsimile()->FindDescendantByType(SURFACE);
    assert(surface);
    surface->AddChild(zone);
    this->AttachZone(zone);
    return true;
}

} // namespace vrv
