/*
 * Xournal++
 *
 * The formats of the kinds which the program has itself, for the table in ElementFormat.cpp. Each has a file of its
 * own.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

namespace xoj::xojfile {

class ElementFormat;

const ElementFormat& strokeFormat();
const ElementFormat& shapeFormat();
const ElementFormat& textFormat();
const ElementFormat& formulaFormat();
const ElementFormat& imageFormat();
const ElementFormat& linkFormat();

}  // namespace xoj::xojfile
