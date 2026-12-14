//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include "qpdf-tools-private.h"
#include <algorithm>

//
// 'get_box()' - Get a page box, reduced to its intersection with the
//               MediaBox as the PDF spec says.  Falls back if the box is
//               missing or lies completely outside the MediaBox.
//

static QPDFObjectHandle
get_box(QPDFObjectHandle page,
	const char *key,
	QPDFObjectHandle fallback) // {{{
{
  if (!page.hasKey(key))
    return (fallback);

  QPDFObjectHandle box = page.getKey(key),
		   media = page.getKey("/MediaBox");

  if (!box.isRectangle() || !media.isRectangle())
    return (box);

  QPDFObjectHandle::Rectangle b = box.getArrayAsRectangle(),
			      m = media.getArrayAsRectangle();
  double llx = std::min(b.llx, b.urx),
	 lly = std::min(b.lly, b.ury),
	 urx = std::max(b.llx, b.urx),
	 ury = std::max(b.lly, b.ury);
  double mllx = std::min(m.llx, m.urx),
	 mlly = std::min(m.lly, m.ury),
	 murx = std::max(m.llx, m.urx),
	 mury = std::max(m.lly, m.ury);

  if (llx >= mllx && lly >= mlly && urx <= murx && ury <= mury)
    return (box);

  llx = std::max(llx, mllx);
  lly = std::max(lly, mlly);
  urx = std::min(urx, murx);
  ury = std::min(ury, mury);

  if (llx >= urx || lly >= ury)
    return (fallback);

  return (QPDFObjectHandle::newFromRectangle(
	      QPDFObjectHandle::Rectangle(llx, lly, urx, ury)));
}
// }}}

QPDFObjectHandle
_cfPDFToPDFGetMediaBox(QPDFObjectHandle page) // {{{
{
  return (page.getKey("/MediaBox"));
}
// }}}

QPDFObjectHandle
_cfPDFToPDFGetCropBox(QPDFObjectHandle page) // {{{
{
  return (get_box(page, "/CropBox", page.getKey("/MediaBox")));
}
// }}}

QPDFObjectHandle
_cfPDFToPDFGetBleedBox(QPDFObjectHandle page) // {{{
{
  return (get_box(page, "/BleedBox", _cfPDFToPDFGetCropBox(page)));
}
// }}}

QPDFObjectHandle
_cfPDFToPDFGetTrimBox(QPDFObjectHandle page) // {{{
{
  return (get_box(page, "/TrimBox", _cfPDFToPDFGetCropBox(page)));
}
// }}}

QPDFObjectHandle
_cfPDFToPDFGetArtBox(QPDFObjectHandle page) // {{{
{
  return (get_box(page, "/ArtBox", _cfPDFToPDFGetCropBox(page)));
}
// }}}

QPDFObjectHandle
_cfPDFToPDFMakePage(QPDF &pdf,
		    const std::map<std::string,QPDFObjectHandle> &xobjs,
		    QPDFObjectHandle mediabox,
		    const std::string &content) // {{{
{
  QPDFObjectHandle ret = QPDFObjectHandle::newDictionary();
  ret.replaceKey("/Type", QPDFObjectHandle::newName("/Page"));

  auto resdict = QPDFObjectHandle::newDictionary();
  resdict.replaceKey("/XObject", QPDFObjectHandle::newDictionary(xobjs));
  ret.replaceKey("/Resources", resdict);
  ret.replaceKey("/MediaBox", mediabox);
  ret.replaceKey("/Contents", QPDFObjectHandle::newStream(&pdf, content));

  return (ret);
}
// }}}

QPDFObjectHandle
_cfPDFToPDFMakeBox(double x1,
		   double y1,
		   double x2,
		   double y2) // {{{
{
  QPDFObjectHandle ret = QPDFObjectHandle::newArray();
  ret.appendItem(QPDFObjectHandle::newReal(x1));
  ret.appendItem(QPDFObjectHandle::newReal(y1));
  ret.appendItem(QPDFObjectHandle::newReal(x2));
  ret.appendItem(QPDFObjectHandle::newReal(y2));
  return (ret);
}
// }}}
