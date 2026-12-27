/*
 * Xournal++
 *
 * The kinds of elements which the program has itself, for the table in ElementKind.cpp. Each has a file of its own.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

namespace xoj::kinds {

class ElementKind;

const ElementKind& strokeKind();
const ElementKind& shapeKind();
const ElementKind& textKind();
const ElementKind& formulaKind();
const ElementKind& imageKind();
const ElementKind& linkKind();

}  // namespace xoj::kinds
