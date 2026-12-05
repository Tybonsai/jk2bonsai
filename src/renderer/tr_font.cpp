// tr_font.c
//
//
#include "tr_local.h"
//#include "../qcommon/qcommon.h"

#include "tr_local.h"
#include "tr_font.h"

#include <vector>
#include <map>
#include <string>

using namespace std;


inline int Round(float value)
{
	return((int)floorf(value + 0.5f));
}

int							fontIndex;	// entry 0 is reserved index for missing/invalid, else ++ with each new font registered
vector<CFontInfo *>			fontArray;
typedef map<string, int>	fontIndexMap_t;
							fontIndexMap_t fontIndexMap;
//paletteRGBA_c				lastcolour;

// =============================== some korean stuff =======================================

#define KSC5601_HANGUL_HIBYTE_START		0xB0	// range is...
#define KSC5601_HANGUL_HIBYTE_STOP		0xC8	// ... inclusive
#define KSC5601_HANGUL_LOBYTE_LOBOUND	0xA0	// range is...
#define KSC5601_HANGUL_LOBYTE_HIBOUND	0xFF	// ...bounding (ie only valid in between these points, but NULLs in charsets for these codes)
#define KSC5601_HANGUL_CODES_PER_ROW	96		// 2 more than the number of glyphs

extern qboolean Language_IsKorean( void );

static inline bool Korean_ValidKSC5601Hangul( byte _iHi, byte _iLo )
{
	return (_iHi >=KSC5601_HANGUL_HIBYTE_START		&&
			_iHi <=KSC5601_HANGUL_HIBYTE_STOP		&&
			_iLo > KSC5601_HANGUL_LOBYTE_LOBOUND	&&
			_iLo < KSC5601_HANGUL_LOBYTE_HIBOUND
			);
}

static inline bool Korean_ValidKSC5601Hangul( unsigned int uiCode )
{
	return Korean_ValidKSC5601Hangul( uiCode >> 8, uiCode & 0xFF );
}


// takes a KSC5601 double-byte hangul code and collapses down to a 0..n glyph index...
// Assumes rows are 96 wide (glyph slots), not 94 wide (actual glyphs), so I can ignore boundary markers
//
// (invalid hangul codes will return 0)
//
static int Korean_CollapseKSC5601HangulCode(unsigned int uiCode)
{
	if (Korean_ValidKSC5601Hangul( uiCode ))
	{
		uiCode -= (KSC5601_HANGUL_HIBYTE_START * 256) + KSC5601_HANGUL_LOBYTE_LOBOUND;	// sneaky maths on both bytes, reduce to 0x0000 onwards
		uiCode  = ((uiCode >> 8) * KSC5601_HANGUL_CODES_PER_ROW) + (uiCode & 0xFF);
		return uiCode;
	}
	return 0;
}

static int Korean_InitFields(int &iGlyphTPs, const char *&psLang)
{
	psLang		= "kor";
	iGlyphTPs	= GLYPH_MAX_KOREAN_SHADERS;
	return 32;	// m_iAsianGlyphsAcross
}

// ======================== some taiwanese stuff ==============================

// (all ranges inclusive for Big5)...
//
#define BIG5_HIBYTE_START0		0xA1	// (misc chars + level 1 hanzi)
#define BIG5_HIBYTE_STOP0		0xC6	//
#define BIG5_HIBYTE_START1		0xC9	// (level 2 hanzi)
#define BIG5_HIBYTE_STOP1		0xF9	//
#define BIG5_LOBYTE_LOBOUND0	0x40	//
#define BIG5_LOBYTE_HIBOUND0	0x7E	//
#define BIG5_LOBYTE_LOBOUND1	0xA1	//
#define BIG5_LOBYTE_HIBOUND1	0xFE	//
#define BIG5_CODES_PER_ROW		160		// 3 more than the number of glyphs

extern qboolean Language_IsTaiwanese( void );

static bool Taiwanese_ValidBig5Code( unsigned int uiCode )
{
	const byte _iHi = (uiCode >> 8)&0xFF;
	if (	(_iHi >= BIG5_HIBYTE_START0 && _iHi <= BIG5_HIBYTE_STOP0)
		||	(_iHi >= BIG5_HIBYTE_START1 && _iHi <= BIG5_HIBYTE_STOP1)
		)
	{
		const byte _iLo = uiCode & 0xFF;

		if ( (_iLo >= BIG5_LOBYTE_LOBOUND0 && _iLo <= BIG5_LOBYTE_HIBOUND0) ||
			 (_iLo >= BIG5_LOBYTE_LOBOUND1 && _iLo <= BIG5_LOBYTE_HIBOUND1)
			)
		{
			return true;
		}
	}

	return false;
}


// only call this when Taiwanese_ValidBig5Code() has already returned true...
//
static bool Taiwanese_IsTrailingPunctuation( unsigned int uiCode )
{
	// so far I'm just counting the first 21 chars, those seem to be all the basic punctuation...
	//
	if (	uiCode >= ((BIG5_HIBYTE_START0<<8)|BIG5_LOBYTE_LOBOUND0) &&
			uiCode <  (((BIG5_HIBYTE_START0<<8)|BIG5_LOBYTE_LOBOUND0)+20)
		)
	{
		return true;
	}

	return false;
}


// takes a BIG5 double-byte code (including level 2 hanzi) and collapses down to a 0..n glyph index...
// Assumes rows are 160 wide (glyph slots), not 157 wide (actual glyphs), so I can ignore boundary markers
//
// (invalid big5 codes will return 0)
//
static int Taiwanese_CollapseBig5Code( unsigned int uiCode )
{
	if (Taiwanese_ValidBig5Code( uiCode ))
	{
		uiCode -= (BIG5_HIBYTE_START0 * 256) + BIG5_LOBYTE_LOBOUND0;	// sneaky maths on both bytes, reduce to 0x0000 onwards
		if ( (uiCode & 0xFF) >= (BIG5_LOBYTE_LOBOUND1-1)-BIG5_LOBYTE_LOBOUND0)
		{
			uiCode -= ((BIG5_LOBYTE_LOBOUND1-1) - (BIG5_LOBYTE_HIBOUND0+1)) -1;
		}
		uiCode = ((uiCode >> 8) * BIG5_CODES_PER_ROW) + (uiCode & 0xFF);
		return uiCode;
	}
	return 0;
}

static int Taiwanese_InitFields(int &iGlyphTPs, const char *&psLang)
{
	psLang		= "tai";
	iGlyphTPs	= GLYPH_MAX_TAIWANESE_SHADERS;
	return 64;	// m_iAsianGlyphsAcross
}

// ======================== some Japanese stuff ==============================


// ( all ranges inclusive for Shift-JIS )
//
#define SHIFTJIS_HIBYTE_START0	0x81
#define SHIFTJIS_HIBYTE_STOP0	0x9F
#define SHIFTJIS_HIBYTE_START1	0xE0
#define SHIFTJIS_HIBYTE_STOP1	0xEF
//
#define SHIFTJIS_LOBYTE_START0	0x40
#define SHIFTJIS_LOBYTE_STOP0	0x7E
#define SHIFTJIS_LOBYTE_START1	0x80
#define SHIFTJIS_LOBYTE_STOP1	0xFC
#define SHIFTJIS_CODES_PER_ROW	(((SHIFTJIS_LOBYTE_STOP0-SHIFTJIS_LOBYTE_START0)+1)+((SHIFTJIS_LOBYTE_STOP1-SHIFTJIS_LOBYTE_START1)+1))


extern qboolean Language_IsJapanese( void );

static bool Japanese_ValidShiftJISCode( byte _iHi, byte _iLo )
{
	if (	(_iHi >= SHIFTJIS_HIBYTE_START0 && _iHi <= SHIFTJIS_HIBYTE_STOP0)
		||	(_iHi >= SHIFTJIS_HIBYTE_START1 && _iHi <= SHIFTJIS_HIBYTE_STOP1)
		)
	{
		if ( (_iLo >= SHIFTJIS_LOBYTE_START0 && _iLo <= SHIFTJIS_LOBYTE_STOP0) ||
			 (_iLo >= SHIFTJIS_LOBYTE_START1 && _iLo <= SHIFTJIS_LOBYTE_STOP1)
			)
		{
			return true;
		}
	}

	return false;
}

static inline bool Japanese_ValidShiftJISCode( unsigned int uiCode )
{
	return Japanese_ValidShiftJISCode( uiCode >> 8, uiCode & 0xFF );
}


// only call this when Japanese_ValidShiftJISCode() has already returned true...
//
static bool Japanese_IsTrailingPunctuation( unsigned int uiCode )
{
	// so far I'm just counting the first 18 chars, those seem to be all the basic punctuation...
	//
	if (	uiCode >= ((SHIFTJIS_HIBYTE_START0<<8)|SHIFTJIS_LOBYTE_START0) &&
			uiCode <  (((SHIFTJIS_HIBYTE_START0<<8)|SHIFTJIS_LOBYTE_START0)+18)
		)
	{
		return true;
	}

	return false;
}


// takes a ShiftJIS double-byte code and collapse down to a 0..n glyph index...
//
// (invalid codes will return 0)
//
static int Japanese_CollapseShiftJISCode( unsigned int uiCode )
{
	if (Japanese_ValidShiftJISCode( uiCode ))
	{
		uiCode -= ((SHIFTJIS_HIBYTE_START0<<8)|SHIFTJIS_LOBYTE_START0);	// sneaky maths on both bytes, reduce to 0x0000 onwards

		if ( (uiCode & 0xFF) >= (SHIFTJIS_LOBYTE_START1)-SHIFTJIS_LOBYTE_START0)
		{
			uiCode -= ((SHIFTJIS_LOBYTE_START1)-SHIFTJIS_LOBYTE_STOP0)-1;
		}

		if ( ((uiCode>>8)&0xFF) >= (SHIFTJIS_HIBYTE_START1)-SHIFTJIS_HIBYTE_START0)
		{
			uiCode -= (((SHIFTJIS_HIBYTE_START1)-SHIFTJIS_HIBYTE_STOP0)-1) << 8;
		}

		uiCode = ((uiCode >> 8) * SHIFTJIS_CODES_PER_ROW) + (uiCode & 0xFF);

		return uiCode;
	}
	return 0;
}


static int Japanese_InitFields(int &iGlyphTPs, const char *&psLang)
{
	psLang		= "jap";
	iGlyphTPs	= GLYPH_MAX_JAPANESE_SHADERS;
	return 64;	// m_iAsianGlyphsAcross
}

// ============================================================================


// takes char *, returns integer char at that point, and advances char * on by enough bytes to move
//	past the letter (either western 1 byte or Asian multi-byte)...
//
// looks messy, but the actual execution route is quite short, so it's fast...
//
unsigned int AnyLanguage_ReadCharFromString( const char *psText, int *piAdvanceCount, qboolean *pbIsTrailingPunctuation /* = NULL */)
{
	const byte *psString = (const byte *) psText;	// avoid sign-promote bug
	unsigned int uiLetter;

	if ( Language_IsKorean() )
	{
		if ( Korean_ValidKSC5601Hangul( psString[0], psString[1] ))
		{
			uiLetter = (psString[0] * 256) + psString[1];
			*piAdvanceCount = 2;

			// not going to bother testing for korean punctuation here, since korean already
			//	uses spaces, and I don't have the punctuation glyphs defined, only the basic 2350 hanguls
			//
			if ( pbIsTrailingPunctuation)
			{
				*pbIsTrailingPunctuation = qfalse;
			}

			return uiLetter;
		}
	}
	else
	if ( Language_IsTaiwanese() )
	{
		if ( Taiwanese_ValidBig5Code( (psString[0] * 256) + psString[1] ))
		{
			uiLetter = (psString[0] * 256) + psString[1];
			*piAdvanceCount = 2;

			// need to ask if this is a trailing (ie like a comma or full-stop) punctuation?...
			//
			if ( pbIsTrailingPunctuation)
			{
				*pbIsTrailingPunctuation = Taiwanese_IsTrailingPunctuation( uiLetter ) ? qtrue : qfalse;
			}

			return uiLetter;
		}
	}
	else
	if ( Language_IsJapanese() )
	{
		if ( Japanese_ValidShiftJISCode( psString[0], psString[1] ))
		{
			uiLetter = (psString[0] * 256) + psString[1];
			*piAdvanceCount = 2;

			// need to ask if this is a trailing (ie like a comma or full-stop) punctuation?...
			//
			if ( pbIsTrailingPunctuation)
			{
				*pbIsTrailingPunctuation = Japanese_IsTrailingPunctuation( uiLetter ) ? qtrue : qfalse;
			}

			return uiLetter;
		}
	}

	// ... must not have been an MBCS code...
	//
	uiLetter = psString[0];
	*piAdvanceCount = 1;

	if (pbIsTrailingPunctuation)
	{
		*pbIsTrailingPunctuation = (uiLetter == '!' ||
									uiLetter == '?' ||
									uiLetter == ',' ||
									uiLetter == '.' ||
									uiLetter == ';' ||
									uiLetter == ':'
									) ? qtrue : qfalse;
	}

	return uiLetter;
}

// needed for subtitle printing since original code no longer worked once camera bar height was changed to 480/10
//	rather than refdef height / 10. I now need to bodge the coords to come out right.
//
qboolean Language_IsAsian(void)
{
	return (Language_IsKorean() || Language_IsTaiwanese() || Language_IsJapanese()) ? qtrue : qfalse;
}

qboolean Language_UsesSpaces(void)
{
	return (!(Language_IsTaiwanese() || Language_IsJapanese())) ? qtrue : qfalse;
}


// ======================================================================

CFontInfo::CFontInfo(const char *fontName)
{
	int			len, i;
	void		*buff;
	dfontdat_t	*fontdat;

	COM_StripExtension(fontName, m_sFontName, sizeof(m_sFontName));	// so we get better error printing if failed to load shader (ie lose ".fontdat")

	len = ri.FS_ReadFile(fontName, NULL);
	if (len == sizeof(dfontdat_t))
	{
		ri.FS_ReadFile(fontName, &buff);
		fontdat = (dfontdat_t *)buff;

		for(i = 0; i < GLYPH_COUNT; i++)
		{
			mGlyphs[i] = fontdat->mGlyphs[i];
		}
		mPointSize = fontdat->mPointSize;
		mHeight = fontdat->mHeight;
		mAscender = fontdat->mAscender;
		mDescender = fontdat->mDescender;
		mAsianHack = fontdat->mKoreanHack;
		mbRoundCalcs = !!strstr(fontName,"ergo");

		ri.FS_FreeFile(buff);

		mShader = RE_RegisterShaderNoMip(m_sFontName);
	}
	else
	{
		if (len >= 0)
			ri.Printf( PRINT_WARNING, "CFontInfo: Invalid font data %s\n", fontName );

		mHeight = 0;
		mShader = 0;
		mPointSize = 0;
	}

	FlagNoAsianGlyphs();
	UpdateAsianIfNeeded(true);

	// finished...
	fontArray.resize(fontIndex + 1);
	m_handle = fontIndex;
	fontArray[fontIndex++] = this;

	m_numVariants = 0;
}

int CFontInfo::GetHandle() {
	return m_handle;
}

void CFontInfo::AddVariant(CFontInfo * replacer) {
	m_variants[m_numVariants++] = replacer;
}

int CFontInfo::GetNumVariants() {
	return m_numVariants;
}

CFontInfo *CFontInfo::GetVariant(int index) {
	return m_variants[index];
}

extern int Language_GetIntegerValue(void);

void CFontInfo::UpdateAsianIfNeeded( bool bForceReEval /* = false */ )
{
	// if asian language, then provide an alternative glyph set and fill in relevant fields...
	//
	if (mHeight)	// western charset exists in first place?
	{
		qboolean bKorean	= Language_IsKorean();
		qboolean bTaiwanese	= Language_IsTaiwanese();
		qboolean bJapanese	= Language_IsJapanese();

		if (bKorean || bTaiwanese || bJapanese)
		{
			const int iThisLanguage = Language_GetIntegerValue();

			int iCappedHeight = mHeight < 16 ? 16: mHeight;	// arbitrary limit on small char sizes because Asian chars don't squash well

			if (m_iAsianLanguageLoaded != iThisLanguage || !AsianGlyphsAvailable() || bForceReEval)
			{
				m_iAsianLanguageLoaded  = iThisLanguage;

				int iGlyphTPs = 0;
				const char *psLang = NULL;

				if (bKorean)
				{
					m_iAsianGlyphsAcross = Korean_InitFields(iGlyphTPs, psLang);
				}
				else
				if (bTaiwanese)
				{
					m_iAsianGlyphsAcross = Taiwanese_InitFields(iGlyphTPs, psLang);
				}
				else
				if (bJapanese)
				{
					m_iAsianGlyphsAcross = Japanese_InitFields(iGlyphTPs, psLang);
				}


				// textures need loading...
				//
				if (m_sFontName[0])
				{
					// Use this sometime if we need to do logic to load alternate-height glyphs to better fit other fonts.
					// (but for now, we just use the one glyph set)
					//
				}

				for (int i = 0; i < iGlyphTPs; i++)
				{
					// (Note!!  assumption for S,T calculations: all Asian glyph textures pages are square except for last one)
					//
					char sTemp[MAX_QPATH];
					Com_sprintf(sTemp,sizeof(sTemp), "fonts/%s_%d_1024_%d", psLang, 1024/m_iAsianGlyphsAcross, i);
					//
					// returning 0 here will automatically inhibit Asian glyph calculations at runtime...
					//
					m_hAsianShaders[i] = RE_RegisterShaderNoMip( sTemp );
				}

				// for now I'm hardwiring these, but if we ever have more than one glyph set per language then they'll be changed...
				//
				m_iAsianPagesLoaded = iGlyphTPs;	// not necessarily true, but will be safe, and show up obvious if something missing
				m_bAsianLastPageHalfHeight = true;

				bForceReEval = true;
			}

			if (bForceReEval)
			{
				// now init the Asian member glyph fields to make them come out the same size as the western ones
				//	that they serve as an alternative for...
				//
				m_AsianGlyph.width			= iCappedHeight;	// square Asian chars same size as height of western set
				m_AsianGlyph.height			= iCappedHeight;	// ""
				m_AsianGlyph.horizAdvance	= iCappedHeight + ((bTaiwanese||bJapanese)?3:-1);	// Asian chars contain a small amount of space in the glyph
				m_AsianGlyph.horizOffset	= 0;				// ""
				// .. or you can use the mKoreanHack value (which is the same number as the calc below)
				m_AsianGlyph.baseline		= mAscender + ((iCappedHeight - mHeight) >> 1);
			}
		}
		else
		{
			// not using Asian...
			//
			FlagNoAsianGlyphs();
		}
	}
	else
	{
		// no western glyphs available, so don't attempt to match asian...
		//
		FlagNoAsianGlyphs();
	}
}

// needed to add *piShader param because of multiple TPs,
//	if not passed in, then I also skip S,T calculations for re-usable static asian glyphinfo struct...
//
const glyphInfo_t *CFontInfo::GetLetter(const unsigned int uiLetter, int *piShader /* = NULL */)
{
	if ( AsianGlyphsAvailable() )
	{
		int iCollapsedAsianCode = 0;

		// small definition private to this module, I don't normally use language numbers in this module but switch-case is more useful.
		// This is for a small set of hacks to do with onconsistant windows glyph placement...(sigh)
		//
		typedef enum
		{
			eDefault,
			//eKorean,
			eTaiwanese,	// 15x15 glyphs tucked against BR of 16x16 space
			eJapanese	// 15x15 glyphs tucked against TL of 16x16 space
		} Language_e;

		Language_e eLanguage = eDefault;

		if ( Language_IsKorean() )
		{
			iCollapsedAsianCode = Korean_CollapseKSC5601HangulCode( uiLetter );
		}
		else
		if ( Language_IsTaiwanese() )
		{
			iCollapsedAsianCode = Taiwanese_CollapseBig5Code( uiLetter );
			eLanguage = eTaiwanese;
		}
		else
		if ( Language_IsJapanese() )
		{
			iCollapsedAsianCode = Japanese_CollapseShiftJISCode( uiLetter );
			eLanguage = eJapanese;
		}

		if (iCollapsedAsianCode)
		{
			if (piShader)
			{
				// (Note!!  assumption for S,T calculations: all asian glyph textures pages are square except for last one
				//			which may or may not be half height)
				//
				int iTexturePageIndex = iCollapsedAsianCode / (m_iAsianGlyphsAcross * m_iAsianGlyphsAcross);

				if (iTexturePageIndex > m_iAsianPagesLoaded)
				{
					assert(0);				// should never happen
					iTexturePageIndex = 0;
				}

				iCollapsedAsianCode -= iTexturePageIndex *  (m_iAsianGlyphsAcross * m_iAsianGlyphsAcross);

				const int iColumn	= iCollapsedAsianCode % m_iAsianGlyphsAcross;
				const int iRow		= iCollapsedAsianCode / m_iAsianGlyphsAcross;
				const bool bHalfT	= (iTexturePageIndex == (m_iAsianPagesLoaded - 1) && m_bAsianLastPageHalfHeight);
				const int iAsianGlyphsDown = (bHalfT) ? m_iAsianGlyphsAcross / 2 : m_iAsianGlyphsAcross;

				switch (eLanguage)
				{
					default:
					{
						// standard (also Korean)...
						//
						m_AsianGlyph.s  = (float)( iColumn    ) / (float)m_iAsianGlyphsAcross;
						m_AsianGlyph.t  = (float)( iRow       ) / (float)  iAsianGlyphsDown;
						m_AsianGlyph.s2 = (float)( iColumn + 1) / (float)m_iAsianGlyphsAcross;
						m_AsianGlyph.t2 = (float)( iRow + 1   ) / (float)  iAsianGlyphsDown;
					}
					break;

					case eTaiwanese:
					{
						m_AsianGlyph.s  = (float)(((1024 / m_iAsianGlyphsAcross) * ( iColumn    ))+1) / 1024.0f;
						m_AsianGlyph.t  = (float)(((1024 / iAsianGlyphsDown    ) * ( iRow       ))+1) / 1024.0f;
						m_AsianGlyph.s2 = (float)(((1024 / m_iAsianGlyphsAcross) * ( iColumn+1  ))  ) / 1024.0f;
						m_AsianGlyph.t2 = (float)(((1024 / iAsianGlyphsDown    ) * ( iRow+1     ))  ) / 1024.0f;
					}
					break;

					case eJapanese:
					{
						m_AsianGlyph.s  = (float)(((1024 / m_iAsianGlyphsAcross) * ( iColumn    ))  ) / 1024.0f;
						m_AsianGlyph.t  = (float)(((1024 / iAsianGlyphsDown    ) * ( iRow       ))  ) / 1024.0f;
						m_AsianGlyph.s2 = (float)(((1024 / m_iAsianGlyphsAcross) * ( iColumn+1  ))-1) / 1024.0f;
						m_AsianGlyph.t2 = (float)(((1024 / iAsianGlyphsDown    ) * ( iRow+1     ))-1) / 1024.0f;
					}
					break;
				}
				*piShader = m_hAsianShaders[ iTexturePageIndex ];
			}
			return &m_AsianGlyph;
		}
	}

	if (piShader)
	{
		*piShader = GetShader();
	}

	return(mGlyphs + (uiLetter & 0xff));
}


const int CFontInfo::GetAsianCode(unsigned int uiLetter) const
{
	int iCollapsedAsianCode = 0;

	if (AsianGlyphsAvailable())
	{
		if ( Language_IsKorean() )
		{
			iCollapsedAsianCode = Korean_CollapseKSC5601HangulCode( uiLetter );
		}
		else
		if ( Language_IsTaiwanese() )
		{
			iCollapsedAsianCode = Taiwanese_CollapseBig5Code( uiLetter );
		}
		else
		if ( Language_IsJapanese() )
		{
			iCollapsedAsianCode = Japanese_CollapseShiftJISCode( uiLetter );
		}
	}

	return iCollapsedAsianCode;
}


const int CFontInfo::GetLetterWidth(unsigned int uiLetter) const
{
	if ( GetAsianCode(uiLetter) )
	{
		return m_AsianGlyph.width;
	}

	uiLetter &= 0xff;
	if(mGlyphs[uiLetter].width)
	{
		return(mGlyphs[uiLetter].width);
	}
	return(mGlyphs['.'].width);
}

const int CFontInfo::GetLetterHorizAdvance(unsigned int uiLetter) const
{
	if ( GetAsianCode(uiLetter) )
	{
		return m_AsianGlyph.horizAdvance;
	}

	uiLetter &= 0xff;
	if(mGlyphs[uiLetter].horizAdvance)
	{
		return(mGlyphs[uiLetter].horizAdvance);
	}
	return(mGlyphs['.'].horizAdvance);
}

CFontInfo *GetFont(int index)
{
	index &= SET_MASK;
	if((index >= 1) && (index < fontIndex))
	{
		CFontInfo *pFont = fontArray[index];

		if (pFont)
		{
			pFont->UpdateAsianIfNeeded();
		}

		return pFont;
	}
	return(NULL);
}

CFontInfo *RE_Font_GetVariant(CFontInfo *font, float *scale, float xadjust, float yadjust) {
	int variants = font->GetNumVariants();

	if (variants > 0) {
		CFontInfo *variant;
		int requestedSize = font->GetPointSize() * *scale *
			r_fontSharpness->value * glConfig.vidHeight *
			(yadjust / SCREEN_HEIGHT);

		if (requestedSize <= font->GetPointSize())
			return font;

		for (int i = 0; i < variants; i++) {
			variant = font->GetVariant(i);

			if (requestedSize <= variant->GetPointSize())
				break;
		}

		*scale *= (float)font->GetPointSize() / variant->GetPointSize();
		return variant;
	}

	return font;
}

// ======================================================================
// Emoji
//
// ":name:" in any text drawn with a font is drawn as the image gfx/emoji/<name>.tga (shipped in
// assetsmv.pk3, which every server allows). The codes are plain ASCII, so they pass through every
// server and protocol; clients without the images show the code itself.

#define MAX_EMOJI		512
#define MAX_EMOJI_NAME	24

typedef struct {
	char		name[MAX_EMOJI_NAME + 1];
	qhandle_t	shader;		// registered on first use
} emoji_t;

static emoji_t		emojis[MAX_EMOJI];
static int			numEmojis;
static qboolean		emojisListed;
static cvar_t		*cl_emoji;

static bool Emoji_NameChar(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static int Emoji_Compare(const void *a, const void *b)
{
	return Q_stricmp(((const emoji_t *)a)->name, ((const emoji_t *)b)->name);
}

static void Emoji_Reset(void)
{
	numEmojis = 0;
	emojisListed = qfalse;
}

// the list of emoji is the images in gfx/emoji, read the first time a code is looked up
static void Emoji_List(void)
{
	const char	**files;
	int			numFiles, i;

	emojisListed = qtrue;
	numEmojis = 0;

	files = ri.FS_ListFiles("gfx/emoji", ".tga", &numFiles);
	for (i = 0; i < numFiles && numEmojis < MAX_EMOJI; i++) {
		char	name[MAX_QPATH];
		int		len, j;

		COM_StripExtension(files[i], name, sizeof(name));
		len = (int)strlen(name);
		if (len < 1 || len > MAX_EMOJI_NAME)
			continue;
		for (j = 0; j < len && Emoji_NameChar(name[j]); j++)
			;
		if (j != len)
			continue;

		Q_strncpyz(emojis[numEmojis].name, name, sizeof(emojis[numEmojis].name));
		Q_strlwr(emojis[numEmojis].name);
		emojis[numEmojis].shader = 0;
		numEmojis++;
	}
	ri.FS_FreeFileList(files);

	qsort(emojis, numEmojis, sizeof(emojis[0]), Emoji_Compare);
}

qhandle_t RE_Emoji_Find(const char *psText, int *piCodeLen)
{
	emoji_t		key, *found;
	int			len;

	if (psText[0] != ':')
		return 0;

	if (!cl_emoji)
		cl_emoji = ri.Cvar_Get("cl_emoji", "1", CVAR_ARCHIVE);
	if (!cl_emoji->integer)
		return 0;

	for (len = 0; len < MAX_EMOJI_NAME && Emoji_NameChar(psText[1 + len]); len++)
		;
	if (len == 0 || psText[1 + len] != ':')
		return 0;

	if (!emojisListed)
		Emoji_List();
	if (!numEmojis)
		return 0;

	Com_Memcpy(key.name, psText + 1, len);
	key.name[len] = 0;
	found = (emoji_t *)bsearch(&key, emojis, numEmojis, sizeof(emojis[0]), Emoji_Compare);
	if (!found)
		return 0;

	if (!found->shader)
		found->shader = RE_RegisterShader(va("gfx/emoji/%s", found->name));

	if (piCodeLen)
		*piCodeLen = len + 2;
	return found->shader;
}

void R_EmojiList_f(void)
{
	int		i;

	if (!emojisListed)
		Emoji_List();

	ri.Printf(PRINT_ALL, "%i emoji, typed as :name: in your name or chat%s:\n", numEmojis,
		(cl_emoji && !cl_emoji->integer) ? " (shown as text: cl_emoji is 0)" : "");
	for (i = 0; i < numEmojis; i++)
		ri.Printf(PRINT_ALL, "  :%s:\n", emojis[i].name);
}

// an emoji is a square the height of the font's line, with a small gap after it
static float Emoji_Size(const CFontInfo *font, float fScale)
{
	return (float)font->GetHeight() * fScale;
}

static float Emoji_Advance(const CFontInfo *font, float fScale)
{
	return Emoji_Size(font, fScale) * 1.1f;
}

// ======================================================================
// Names in colours and a font of their own
//
// A player's name can be more than its colour codes say: a colour of the player's own for each of
// its codes and a font (nameStyle_t; the client makes the list from the players' config strings,
// cl_names.cpp). Wherever such a name stands in a text drawn with a font, with its colour codes as
// the server has them, its codes take those colours and its letters that font. Other engines draw
// the same name with the codes' own colours.
#define MAX_NAME_STYLES	64

static const char	*nameStyleFonts[NAME_STYLE_FONTS] = { "", "ergoec", "anewhope", "ocr_a" };
static nameStyle_t	nameStyles[MAX_NAME_STYLES];
static int			nameStyleLens[MAX_NAME_STYLES];
static int			numNameStyles;
static byte			nameStyleFirst[256];				// whether a name begins with this byte
static int			nameStyleFontHandles[NAME_STYLE_FONTS];	// 0: not asked for yet, -1: there is none

void RE_Font_SetNameStyles(int count, const nameStyle_t *styles)
{
	numNameStyles = 0;
	memset(nameStyleFirst, 0, sizeof(nameStyleFirst));
	for (int i = 0; i < count && numNameStyles < MAX_NAME_STYLES; i++) {
		nameStyle_t *s = &nameStyles[numNameStyles];

		*s = styles[i];
		s->name[sizeof(s->name) - 1] = 0;
		if (!s->name[0] || (s->numColours <= 0 && s->font <= 0))
			continue;
		if (s->numColours > NAME_STYLE_COLOURS)
			s->numColours = NAME_STYLE_COLOURS;
		if (s->font < 0 || s->font >= NAME_STYLE_FONTS)
			s->font = 0;
		nameStyleLens[numNameStyles] = (int)strlen(s->name);
		nameStyleFirst[(byte)s->name[0]] = 1;
		numNameStyles++;
	}
}

// the style of the name that begins at psText (the longest, if several do) and the name's length
static const nameStyle_t *NameStyle_At(const char *psText, int *piLen)
{
	const nameStyle_t *found = NULL;

	if (!numNameStyles || !nameStyleFirst[(byte)*psText])
		return NULL;
	for (int i = 0; i < numNameStyles; i++) {
		if ((!found || nameStyleLens[i] > *piLen) && !strncmp(psText, nameStyles[i].name, nameStyleLens[i])) {
			found = &nameStyles[i];
			*piLen = nameStyleLens[i];
		}
	}
	return found;
}

// a style's font beside a text's: as high, on the same line. NULL: the text's own font
static CFontInfo *NameStyle_Font(const nameStyle_t *style, CFontInfo *textFont, float fTextScale, float xadjust, float yadjust,
	float *pfScale, float *pfDown)
{
	if (!style || style->font <= 0)
		return NULL;
	if (!nameStyleFontHandles[style->font]) {
		int h = RE_RegisterFont(nameStyleFonts[style->font]);
		nameStyleFontHandles[style->font] = h ? h : -1;
	}
	CFontInfo *font = nameStyleFontHandles[style->font] > 0 ? GetFont(nameStyleFontHandles[style->font]) : NULL;
	if (!font || font == textFont || font->GetPointSize() <= 0)
		return NULL;
	*pfScale = fTextScale * (float)textFont->GetPointSize() / (float)font->GetPointSize();
	*pfDown = (font->GetHeight() - (font->GetDescender() >> 1)) * *pfScale
		- (textFont->GetHeight() - (textFont->GetDescender() >> 1)) * fTextScale;
	return font;
}

// ======================================================================

int RE_Font_StrLenPixels(const char *psText, const int iFontHandle, float fScale, float xadjust, float yadjust)
{
	CFontInfo	*curfont;
	float 		fTotalWidth = 0.0f;

	curfont = GetFont(iFontHandle);
	if(!curfont)
	{
		return(0);
	}

	curfont = RE_Font_GetVariant(curfont, &fScale, xadjust, yadjust);

	float fScaleA = fScale;
	if (Language_IsAsian())
	{
		fScaleA = fScale * 0.75f;
	}

	// colour codes have no width, an emoji code is an emoji wide, and a name with a font of its own
	// is measured in that font: as the text is drawn (RE_Font_DrawString)
	const char			*pch = psText;
	const char			*pStyleEnd = NULL;
	CFontInfo			*pStyleFont = NULL;
	float				fStyleScale = fScale, fStyleDown = 0;

	while (*pch) {
		int iAdvanceCount;

		if (pStyleEnd && pch >= pStyleEnd) {
			pStyleEnd = NULL;
			pStyleFont = NULL;
		}
		if (!pStyleEnd && numNameStyles) {
			int iLen = 0;
			const nameStyle_t *style = NameStyle_At(pch, &iLen);

			if (style) {
				pStyleEnd = pch + iLen;
				pStyleFont = NameStyle_Font(style, curfont, fScale, xadjust, yadjust, &fStyleScale, &fStyleDown);
			}
		}
		if (*pch == '^') {
			++pch;	//skip past ^
			if (*pch)
				++pch;	//skip past the char after ^
			continue;
		}
		if (*pch == ':' && RE_Emoji_Find(pch, &iAdvanceCount)) {
			pch += iAdvanceCount;
			fTotalWidth += Emoji_Advance(curfont, fScale);
			continue;
		}

		unsigned int uiLetter = AnyLanguage_ReadCharFromString(pch, &iAdvanceCount, NULL);

		pch += iAdvanceCount;
		if (pStyleFont)
			fTotalWidth += pStyleFont->GetLetterHorizAdvance(uiLetter) * fStyleScale;
		else
			fTotalWidth += curfont->GetLetterHorizAdvance(uiLetter) * ((uiLetter > 255) ? fScaleA : fScale);
	}

	return (int)(ceilf(fTotalWidth));
}

// not really a font function, but keeps naming consistant...
//
int RE_Font_StrLenChars(const char *psText)
{
	// logic for this function's letter counting must be kept same in this function and RE_Font_DrawString()
	//
	int iCharCount = 0;

	while ( *psText )
	{
		// in other words, colour codes and CR/LF don't count as chars, all else does...
		// (an emoji code is one char)
		//
		int iAdvanceCount;

		if ( *psText == ':' && RE_Emoji_Find( psText, &iAdvanceCount ) )
		{
			psText += iAdvanceCount;
			iCharCount++;
			continue;
		}

		unsigned int uiChar = AnyLanguage_ReadCharFromString( psText, &iAdvanceCount, NULL );
		psText += iAdvanceCount;

		switch (uiChar)
		{
			case '^':	if ( *psText ) psText++;	break;	// colour code (note next-char skip)
			case 10:								break;	// linefeed
			case 13:								break;	// return
			default:	iCharCount++;				break;
		}
	}

	return iCharCount;
}

int RE_Font_HeightPixels(const int iFontHandle, float fScale, float xadjust, float yadjust)
{
	CFontInfo	*curfont;

	curfont = GetFont(iFontHandle);
	if(curfont)
	{
		curfont = RE_Font_GetVariant(curfont, &fScale, xadjust, yadjust);
		return(Round(curfont->GetPointSize() * fScale));
	}
	return(0);
}

// iCharLimit is -1 for "all of string", else MBCS char count...
//
// ox, oy are in virtual screen coordinates
// xadjust is 640 / virtual screen width
// yadjust is 480 / virtual screen height
qboolean gbInShadow = qfalse;	// MUST default to this
extern cvar_t	*mv_coloredTextShadows;
void RE_Font_DrawString(int ox, int oy, const char *psText, const vec4_t rgba, int iFontHandle, int iCharLimit, float fScale, float xadjust, float yadjust)
{
	int					colour, offset;
	float				fox, foy, fx, fy;
	const glyphInfo_t	*pLetter;
	qhandle_t			hShader;
	qboolean			qbThisCharCountsAsLetter;	// logic for this bool must be kept same in this function and RE_Font_StrLenChars()
	bool				colorShadow = (MV_GetCurrentGameversion() == VERSION_1_02 || mv_coloredTextShadows->integer == 1) && mv_coloredTextShadows->integer;
	int					colourChain = 0;

	if(iFontHandle & STYLE_BLINK)
	{
		if((ri.Milliseconds() >> 7) & 1)
		{
			return;
		}
	}

	CFontInfo *curfont = GetFont(iFontHandle);
	if(!curfont)
	{
		return;
	}

	curfont = RE_Font_GetVariant(curfont, &fScale, xadjust, yadjust);
	iFontHandle = curfont->GetHandle() | (iFontHandle & ~SET_MASK);

	float fScaleA = fScale;
	int iAsianYAdjust = 0;
	if (Language_IsAsian())
	{
		fScaleA = fScale * 0.75f;
		iAsianYAdjust = (((float)curfont->GetPointSize() * fScale) - ((float)curfont->GetPointSize() * fScaleA)) / 2;
	}

	// Draw a dropshadow if required
	if (iFontHandle & STYLE_DROPSHADOW) {
		// (fading with the text, as its colour codes do)
		const vec4_t v4DKGREY2 = {0.15f, 0.15f, 0.15f, rgba ? rgba[3] : 1.0f};

		offset = Round(curfont->GetPointSize() * fScale * 0.075f);

		gbInShadow = qtrue;
		RE_Font_DrawString(ox + offset, oy + offset, psText, v4DKGREY2,
			iFontHandle & SET_MASK, iCharLimit, fScale, xadjust, yadjust);
		gbInShadow = qfalse;
	}

	RE_SetColor( rgba );
	const float *pCurColour = rgba;	// to set again after an emoji
	const float fAlpha = rgba ? rgba[3] : 1.0f;
	vec4_t v4CodeColour;			// a colour code's colour, at the text's alpha

	//use floats to avoid text bumping up and down.
	foy = oy;
	fox = ox;

	fx = fox;
	foy += (curfont->GetHeight() - (curfont->GetDescender() >> 1)) * fScale;

	// a name in colours and a font of its own (NameStyle_At): where it ends, which of its colour
	// codes comes next, and its font
	const nameStyle_t	*pStyle = NULL;
	const char			*pStyleEnd = NULL;
	int					iStyleColour = 0;
	CFontInfo			*pStyleFont = NULL;
	float				fStyleScale = fScale, fStyleDown = 0;

	while(*psText)
	{
		int iAdvanceCount;
		qbThisCharCountsAsLetter = qfalse;

		if (pStyle && psText >= pStyleEnd)
		{
			pStyle = NULL;
			pStyleFont = NULL;
		}
		if (!pStyle && numNameStyles)
		{
			int iLen = 0;

			pStyle = NameStyle_At(psText, &iLen);
			if (pStyle)
			{
				pStyleEnd = psText + iLen;
				iStyleColour = 0;
				pStyleFont = NameStyle_Font(pStyle, curfont, fScale, xadjust, yadjust, &fStyleScale, &fStyleDown);
			}
		}

		qhandle_t hEmoji = (*psText == ':') ? RE_Emoji_Find(psText, &iAdvanceCount) : 0;
		if (hEmoji)
		{	// drawn in its own colours (a shadow keeps the shadow's), fading with the text
			const float fSize = Emoji_Size(curfont, fScale);

			psText += iAdvanceCount;
			if (!gbInShadow)
			{
				const vec4_t white = { 1.0f, 1.0f, 1.0f, fAlpha };
				RE_SetColor(white);
			}
			RE_StretchPic(fx, foy - curfont->GetAscender() * fScale - (fSize - curfont->GetAscender() * fScale) * 0.5f,
				fSize, fSize, 0, 0, 1, 1, hEmoji, xadjust, yadjust);
			if (!gbInShadow)
				RE_SetColor(pCurColour);
			fx += Emoji_Advance(curfont, fScale);
			colourChain = 0;
			if (iCharLimit != -1 && !--iCharLimit)
				break;
			continue;
		}

		unsigned int uiLetter = AnyLanguage_ReadCharFromString(psText, &iAdvanceCount, NULL);	// 'psText' ptr has been advanced now
		psText += iAdvanceCount;

		switch( uiLetter )
		{
		case '^':
			if ( !*psText ) break; // If we were given a string ending with '^'
			colour = ColorIndex(*psText);
			colourChain++; // Keep track of the amount of chained colors
			if (pStyle && iStyleColour < pStyle->numColours)
			{	// the name's own colour for this code
				if (!gbInShadow)
				{
					const byte *rgb = pStyle->colours[iStyleColour];

					VectorSet( v4CodeColour, rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f );
					v4CodeColour[3] = fAlpha;
					RE_SetColor( v4CodeColour );
					pCurColour = v4CodeColour;
				}
				iStyleColour++;
			}
			else if (!gbInShadow || (colorShadow && !(colourChain % 2)))
			{ // For colored shadows (when enabled) every second color in a chain is applied to the shadow
				Vector4Copy( g_color_table[colour], v4CodeColour );
				v4CodeColour[3] *= fAlpha;
				RE_SetColor( v4CodeColour );
				pCurColour = v4CodeColour;
			}
			++psText;
			break;
		case 10:						//linefeed
			fx = fox;
			foy += (float)curfont->GetPointSize() * fScale;
			break;
		case 13:						// Return
			break;
		case 32:						// Space
			qbThisCharCountsAsLetter = qtrue;
			if (pStyleFont)
			{
				fx += (float)pStyleFont->GetLetter(' ')->horizAdvance * fStyleScale;
				break;
			}
			pLetter = curfont->GetLetter(' ');
			fx += (float)pLetter->horizAdvance * fScale;
			break;

		default:
			qbThisCharCountsAsLetter = qtrue;
			if (pStyleFont)
			{	// a letter of a name in its own font
				pLetter = pStyleFont->GetLetter( uiLetter, &hShader );
				if(!pLetter->width)
				{
					pLetter = pStyleFont->GetLetter('.', &hShader);
				}
				RE_StretchPic ( fx + pLetter->horizOffset * fStyleScale, foy + fStyleDown - (pLetter->baseline * fStyleScale),
								pLetter->width * fStyleScale, pLetter->height * fStyleScale,
								pLetter->s, pLetter->t, pLetter->s2, pLetter->t2, hShader, xadjust, yadjust);
				fx += (float)pLetter->horizAdvance * fStyleScale;
				break;
			}
			pLetter = curfont->GetLetter( uiLetter, &hShader );			// Description of pLetter
			if(!pLetter->width)
			{
				pLetter = curfont->GetLetter('.');
			}

			// for some reason in JK2MP we DO need these Round() calls, but in SP they cause it to go wrong... ???
			//
			// this 'mbRoundCalcs' stuff is crap, but the only way to make the font code work. Sigh...
			//
			float fThisScale = uiLetter > 255 ? fScaleA : fScale;
			fy = foy - (pLetter->baseline * fThisScale);	//fixed

			RE_StretchPic ( fx + pLetter->horizOffset * fThisScale, // float x
							(uiLetter > 255) ? fy - iAsianYAdjust : fy,	// float y
							pLetter->width * fThisScale,	// float w
							pLetter->height * fThisScale, // float h
							pLetter->s,						// float s1
							pLetter->t,						// float t1
							pLetter->s2,					// float s2
							pLetter->t2,					// float t2
							hShader,						// qhandle_t hShader
							xadjust, yadjust);

			fx += (float)pLetter->horizAdvance * fThisScale;
			break;
		}

		// Reset colourChain if we hit a non colorcode
		if ( uiLetter != '^' ) colourChain = 0;

		if (qbThisCharCountsAsLetter && iCharLimit != -1)
		{
			if (!--iCharLimit)
				break;
		}
	}
	//let it remember the old color //RE_SetColor(NULL);;
}

int RE_RegisterFont_Real(const char *psName)
{
	fontIndexMap_t::iterator it = fontIndexMap.find(psName);
	if (it != fontIndexMap.end() )
	{
		int iIndex = (*it).second;

		CFontInfo *pFont = GetFont(iIndex);
		if (pFont)
		{
			pFont->UpdateAsianIfNeeded();
		}
		else
		{
			return 0;	// iIndex will be 0 anyway, but this makes it clear
		}

		return iIndex;
	}

	// not registered, so...
	//
	{
		char		temp[MAX_QPATH];
		Com_sprintf(temp, MAX_QPATH, "fonts/%s.fontdat", psName);
		CFontInfo *pFont = new CFontInfo(temp);
		if (pFont->GetPointSize() > 0)
		{
			fontIndexMap[psName] = fontIndex - 1;
			return fontIndex - 1;
		}
		else
		{
			fontIndexMap[psName] = 0;	// missing/invalid
		}
	}

	return(0);
}

int RE_RegisterFont(const char *psName) {
	int oriFontHandle = RE_RegisterFont_Real(psName);
	if (oriFontHandle) {
		CFontInfo *oriFont = GetFont(oriFontHandle);

		if (oriFont->GetNumVariants() == 0) {
			for (int i = 0; i < MAX_FONT_VARIANTS; i++) {
				int replacerFontHandle = RE_RegisterFont_Real(va("%s_sharp%i", psName, i + 1));
				if (replacerFontHandle) {
					CFontInfo *replacerFont = GetFont(replacerFontHandle);
					oriFont->AddVariant(replacerFont);
				} else {
					break;
				}
			}
		}
	} else {
		ri.Printf( PRINT_WARNING, "RE_RegisterFont: Couldn't find font %s\n", psName );
	}

	return oriFontHandle;
}

void R_InitFonts(void)
{
	fontIndex = 1;	// entry 0 is reserved for "missing/invalid"
	Emoji_Reset();
	memset(nameStyleFontHandles, 0, sizeof(nameStyleFontHandles));
	cl_emoji = ri.Cvar_Get("cl_emoji", "1", CVAR_ARCHIVE);
}

void R_ShutdownFonts(void)
{
	Emoji_Reset();
	for(int i = 1; i < fontIndex; i++)	// entry 0 is reserved for "missing/invalid"
	{
		delete fontArray[i];
	}
	fontIndexMap.clear();
	fontArray.clear();
	fontIndex = 1;	// entry 0 is reserved for "missing/invalid"
}

