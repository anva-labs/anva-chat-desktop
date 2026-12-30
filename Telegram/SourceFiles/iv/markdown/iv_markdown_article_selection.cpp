/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "iv/markdown/iv_markdown_article_selection.h"

#include "iv/markdown/iv_markdown_prepare_links.h"
#include "iv/markdown/iv_markdown_prepare_serialize.h"
#include "lang/lang_text_entity.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/fields/input_field.h"

#include "styles/style_iv.h"

#include <algorithm>
#include <limits>

namespace Iv::Markdown {
namespace {

constexpr auto kCodeTabColumns = 4;
const auto kPhotoCopyLabel = u"Photo"_q;

[[nodiscard]] TextForMimeData CopyTextForMathSource(QString source) {
	const auto length = int(source.size());
	auto result = TextForMimeData::Simple(std::move(source));
	if (length > 0) {
		result.tags.push_back({
			.offset = 0,
			.length = length,
			.id = Ui::InputField::kTagIvMath,
		});
	}
	return result;
}

struct TableCopySlot {
	const LaidOutTableCell *cell = nullptr;
	bool origin = false;
};

[[nodiscard]] auto BuildTableCopyGrid(const LaidOutBlock &block)
-> std::vector<std::vector<TableCopySlot>> {
	const auto rowCount = int(block.tableRows.size());
	const auto columnCount = int(block.tableColumnWidths.size());
	auto result = std::vector<std::vector<TableCopySlot>>(
		std::max(rowCount, 0),
		std::vector<TableCopySlot>(std::max(columnCount, 0)));
	for (auto rowIndex = 0; rowIndex != rowCount; ++rowIndex) {
		for (const auto &cell : block.tableRows[rowIndex].cells) {
			const auto fromRow = std::clamp(rowIndex, 0, rowCount);
			const auto toRow = std::clamp(rowIndex + cell.rowspan, 0, rowCount);
			const auto fromColumn = std::clamp(cell.column, 0, columnCount);
			const auto toColumn = std::clamp(
				cell.column + cell.colspan,
				0,
				columnCount);
			for (auto currentRow = fromRow; currentRow != toRow; ++currentRow) {
				for (auto currentColumn = fromColumn;
					currentColumn != toColumn;
					++currentColumn) {
					auto &slot = result[currentRow][currentColumn];
					slot.cell = &cell;
					slot.origin = (currentRow == rowIndex)
						&& (currentColumn == cell.column);
				}
			}
		}
	}
	return result;
}

[[nodiscard]] QRect ClipRectHorizontally(QRect rect, QRect clip) {
	if (rect.isEmpty() || clip.isEmpty()) {
		return QRect();
	}
	const auto left = std::max(rect.x(), clip.x());
	const auto right = std::min(
		rect.x() + rect.width(),
		clip.x() + clip.width());
	return QRect(
		left,
		rect.y(),
		std::max(right - left, 0),
		rect.height());
}

[[nodiscard]] QRect VisibleTextRect(QRect textRect, QRect outerRect) {
	return ClipRectHorizontally(textRect, outerRect);
}

void RefreshBlockSegmentRect(
		const LaidOutBlock &block,
		SelectableSegment *segment) {
	if (!segment) {
		return;
	}
	switch (segment->kind) {
	case SelectableSegmentKind::DisplayMath:
		segment->outerRect = block.visibleFormulaRect;
		break;
	case SelectableSegmentKind::Table:
		segment->outerRect = block.visibleTableRect;
		break;
	case SelectableSegmentKind::Placeholder:
	case SelectableSegmentKind::Photo:
	case SelectableSegmentKind::Media:
		segment->outerRect = block.visibleMediaRect;
		break;
	case SelectableSegmentKind::ButtonRow:
		segment->outerRect = block.outer;
		break;
	case SelectableSegmentKind::CodeBlock:
		segment->outerRect = block.outer;
		segment->textRect = VisibleTextRect(
			block.textRect,
			block.contentRect.isEmpty() ? block.outer : block.contentRect);
		break;
	case SelectableSegmentKind::TextLeaf: {
		auto sourceRect = QRect();
		auto containerRect = block.outer;
		auto interactionRect = QRect();
		if (segment->leaf == &block.leaf) {
			sourceRect = block.textRect;
			if (block.kind == PreparedBlockKind::Details) {
				interactionRect = block.headerRect;
				containerRect = block.headerRect;
			} else if (block.kind == PreparedBlockKind::CodeBlock) {
				containerRect = block.contentRect;
			}
		} else if (segment->leaf == &block.labelLeaf) {
			sourceRect = block.labelRect;
			containerRect = block.headerRect.isEmpty()
				? block.outer
				: block.headerRect;
		} else if (segment->leaf == &block.subtitleLeaf) {
			sourceRect = block.subtitleRect;
			containerRect = block.headerRect.isEmpty()
				? block.outer
				: block.headerRect;
		} else if (segment->leaf == &block.actionLeaf) {
			sourceRect = block.actionRect;
		}
		const auto visibleRect = VisibleTextRect(sourceRect, containerRect);
		segment->outerRect = interactionRect.isEmpty()
			? visibleRect
			: interactionRect;
		segment->textRect = visibleRect;
	} break;
	}
}

[[nodiscard]] TextForMimeData CopyTextForDisplayMath(const LaidOutBlock &block) {
	return CopyTextForMathSource(block.copyText);
}

[[nodiscard]] TextForMimeData CopyTextForCodeBlock(
		const LaidOutBlock &block,
		TextSelection selection = AllTextSelection) {
	if (selection == AllTextSelection) {
		auto rich = block.codeText;
		if (!rich.text.isEmpty()) {
			rich.entities.push_back(EntityInText(
				EntityType::Pre,
				0,
				rich.text.size(),
				block.codeLanguage));
			SortEntities(&rich);
		}
		return TextForMimeData::Rich(std::move(rich));
	}
	auto from = 0;
	auto to = 0;
	auto displayPosition = 0;
	auto column = 0;
	auto found = false;
	const auto &text = block.codeText.text;
	for (auto i = 0, count = int(text.size()); i != count; ++i) {
		const auto ch = text[i];
		const auto width = (ch == QChar::Tabulation)
			? (kCodeTabColumns - (column % kCodeTabColumns))
			: 1;
		const auto nextDisplayPosition = displayPosition + width;
		if (selection.to <= displayPosition) {
			break;
		}
		if (selection.from < nextDisplayPosition
			&& selection.to > displayPosition) {
			if (!found) {
				from = i;
				found = true;
			}
			to = i + 1;
		}
		displayPosition = nextDisplayPosition;
		if (Ui::Text::IsNewline(ch)) {
			column = 0;
		} else {
			column += width;
		}
	}
	if (!found || to <= from) {
		return TextForMimeData();
	}
	auto rich = Ui::Text::Mid(block.codeText, from, to - from);
	if (!rich.text.isEmpty()) {
		rich.entities.push_back(EntityInText(
			EntityType::Pre,
			0,
			rich.text.size(),
			block.codeLanguage));
		SortEntities(&rich);
	}
	return TextForMimeData::Rich(std::move(rich));
}

[[nodiscard]] TextForMimeData CopyTextForTable(const LaidOutBlock &block) {
	const auto rowCount = int(block.tableRows.size());
	const auto columnCount = int(block.tableColumnWidths.size());
	auto result = TextForMimeData();
	const auto grid = BuildTableCopyGrid(block);
	if (!block.leaf.isEmpty()) {
		result.append(block.leaf.toTextForMimeData());
		if (rowCount > 0 && columnCount > 0) {
			result.append(u"\n"_q);
		}
	}
	for (auto rowIndex = 0; rowIndex != rowCount; ++rowIndex) {
		if (rowIndex) {
			result.append(u"\n"_q);
		}
		for (auto column = 0; column != columnCount; ++column) {
			if (column) {
				result.append(u"\t"_q);
			}
			const auto &slot = grid[rowIndex][column];
			if (slot.origin && slot.cell) {
				result.append(slot.cell->leaf.toTextForMimeData());
			}
		}
	}
	return result;
}

[[nodiscard]] TextForMimeData CopyTextForTableRange(
		const LaidOutBlock &block,
		int rowFrom,
		int rowTill,
		int columnFrom,
		int columnTill) {
	const auto rowCount = int(block.tableRows.size());
	const auto columnCount = int(block.tableColumnWidths.size());
	rowFrom = std::clamp(rowFrom, 0, rowCount);
	rowTill = std::clamp(rowTill, 0, rowCount);
	columnFrom = std::clamp(columnFrom, 0, columnCount);
	columnTill = std::clamp(columnTill, 0, columnCount);
	if (rowTill <= rowFrom || columnTill <= columnFrom) {
		return TextForMimeData();
	}
	const auto grid = BuildTableCopyGrid(block);
	auto result = TextForMimeData();
	auto emitted = std::vector<const LaidOutTableCell*>();
	for (auto rowIndex = rowFrom; rowIndex != rowTill; ++rowIndex) {
		if (rowIndex != rowFrom) {
			result.append(u"\n"_q);
		}
		for (auto column = columnFrom; column != columnTill; ++column) {
			if (column != columnFrom) {
				result.append(u"\t"_q);
			}
			const auto &slot = grid[rowIndex][column];
			if (slot.cell
				&& (std::find(
					emitted.begin(),
					emitted.end(),
					slot.cell) == emitted.end())) {
				result.append(slot.cell->leaf.toTextForMimeData());
				emitted.push_back(slot.cell);
			}
		}
	}
	return result;
}

[[nodiscard]] TextForMimeData CopyTextForMediaBlock(
		const QString &label,
		const Ui::Text::String &captionLeaf) {
	auto result = label.isEmpty()
		? TextForMimeData()
		: TextForMimeData::Simple(label);
	if (!captionLeaf.isEmpty()) {
		if (!result.empty()) {
			result.append(u"\n"_q);
		}
		result.append(captionLeaf.toTextForMimeData());
	}
	return result;
}

[[nodiscard]] QString MediaBlockCopyLabel(
		const LaidOutBlock &block,
		const QString &fallback = QString()) {
	const auto selectionData = block.mediaBlock
		? block.mediaBlock->selectionData()
		: MediaBlockSelectionData();
	return !selectionData.copyText.isEmpty()
		? selectionData.copyText
		: !block.copyText.isEmpty()
		? block.copyText
		: !block.labelText.isEmpty()
		? block.labelText
		: fallback;
}

[[nodiscard]] TextForMimeData CopyTextForSingleMediaBlock(
		const LaidOutBlock &block,
		const QString &fallback = QString()) {
	return CopyTextForMediaBlock(
		MediaBlockCopyLabel(block, fallback),
		block.leaf);
}

[[nodiscard]] TextForMimeData CopyTextForPhotoBlock(const LaidOutBlock &block) {
	return CopyTextForSingleMediaBlock(block, kPhotoCopyLabel);
}

[[nodiscard]] TextForMimeData CopyTextForPlaceholderBlock(
		const LaidOutBlock &block) {
	return CopyTextForMediaBlock(
		block.labelText.isEmpty() ? block.copyText : block.labelText,
		block.leaf);
}

[[nodiscard]] TextForMimeData CopyTextForMediaLabel(
		const SelectableSegment &segment) {
	if (!segment.block) {
		return TextForMimeData();
	}
	auto label = QString();
	switch (segment.kind) {
	case SelectableSegmentKind::Photo:
		label = MediaBlockCopyLabel(*segment.block, kPhotoCopyLabel);
		break;
	case SelectableSegmentKind::Media:
		label = MediaBlockCopyLabel(*segment.block);
		break;
	case SelectableSegmentKind::Placeholder:
		label = segment.block->labelText.isEmpty()
			? segment.block->copyText
			: segment.block->labelText;
		break;
	default:
		return TextForMimeData();
	}
	return label.isEmpty()
		? TextForMimeData()
		: TextForMimeData::Simple(std::move(label));
}

[[nodiscard]] TextForMimeData CopyTextForButtonRowBlock(
		const LaidOutBlock &block) {
	auto result = TextForMimeData();
	for (const auto &button : block.buttons) {
		if (button.label.isEmpty()) {
			continue;
		}
		if (!result.empty()) {
			result.append(u" "_q);
		}
		result.append(button.label.toTextForMimeData());
	}
	return result;
}

[[nodiscard]] int AddSelectableSegment(
		std::vector<SelectableSegment> *segments,
		SelectableSegment segment) {
	segment.index = int(segments->size());
	segment.length = std::max(segment.length, 0);
	segments->push_back(std::move(segment));
	return segment.index;
}

[[nodiscard]] int LastTableCellSegmentIndex(
		const std::vector<SelectableSegment> *segments,
		int tableSegmentIndex) {
	auto result = tableSegmentIndex;
	const auto table = FindSegment(segments, tableSegmentIndex);
	if (!table) {
		return result;
	}
	if (table->block) {
		const auto &rows = table->block->tableRows;
		for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
			if (!it->cells.empty()) {
				return std::max(result, it->cells.back().segmentIndex);
			}
		}
	}
	for (auto i = tableSegmentIndex + 1, count = int(segments->size());
		i != count && (*segments)[i].tableSegmentIndex == tableSegmentIndex;
		++i) {
		result = i;
	}
	return result;
}

struct SelectedTableCellRange {
	int fromSegment = -1;
	int toSegment = -1;

	[[nodiscard]] bool empty() const {
		return (fromSegment < 0) || (toSegment < fromSegment);
	}
};

[[nodiscard]] std::optional<TextSelection> BaseTextSelectionForSegment(
		const SelectableSegment &segment,
		MarkdownArticleSelection selection) {
	if (selection.empty() || !segment.isTextLeaf()) {
		return std::nullopt;
	}
	selection = NormalizeSelection(selection);
	if (selection.empty()
		|| selection.from.segment > segment.index
		|| selection.to.segment < segment.index) {
		return std::nullopt;
	}
	auto from = 0;
	auto to = SegmentLength(segment);
	if (selection.from.segment == segment.index) {
		from = selection.from.offset;
	}
	if (selection.to.segment == segment.index) {
		to = selection.to.offset;
	}
	from = std::clamp(from, 0, SegmentLength(segment));
	to = std::clamp(to, 0, SegmentLength(segment));
	if (from >= to) {
		return std::nullopt;
	}
	return TextSelection(uint16(from), uint16(to));
}

[[nodiscard]] SelectedTableCellRange ResolveSelectedTableCellRange(
		const LaidOutBlock &block,
		const std::vector<SelectableSegment> &segments,
		MarkdownArticleSelection normalized) {
	if (normalized.empty()) {
		return {};
	}
	auto firstIncluded = -1;
	auto lastIncluded = -1;
	auto anyNonEmpty = false;
	for (const auto &row : block.tableRows) {
		for (const auto &cell : row.cells) {
			const auto segment = FindSegment(&segments, cell.segmentIndex);
			if (!segment) {
				continue;
			}
			const auto text = BaseTextSelectionForSegment(
				*segment,
				normalized);
			const auto hasText = text && !text->empty();
			const auto crossedEmpty = (SegmentLength(*segment) == 0)
				&& (segment->index > normalized.from.segment)
				&& (segment->index < normalized.to.segment);
			if (!hasText && !crossedEmpty) {
				continue;
			}
			if (hasText) {
				anyNonEmpty = true;
			}
			if (firstIncluded < 0) {
				firstIncluded = segment->index;
			}
			lastIncluded = std::max(lastIncluded, segment->index);
		}
	}
	if (!anyNonEmpty) {
		return {};
	}
	return {
		.fromSegment = firstIncluded,
		.toSegment = lastIncluded,
	};
}

[[nodiscard]] bool RangeSelectsWholeSegment(
		const SelectableSegment &segment,
		MarkdownArticleSelection selection) {
	selection = NormalizeSelection(selection);
	if (selection.empty()
		|| selection.from.segment > segment.index
		|| selection.to.segment < segment.index) {
		return false;
	}
	auto from = 0;
	auto to = SegmentLength(segment);
	if (selection.from.segment == segment.index) {
		from = selection.from.offset;
	}
	if (selection.to.segment == segment.index) {
		to = selection.to.offset;
	}
	from = std::clamp(from, 0, SegmentLength(segment));
	to = std::clamp(to, 0, SegmentLength(segment));
	return (from < to);
}

struct RichPageSliceEndpoint {
	std::vector<PreparedEditBlockContainerStep> steps;
	int blockIndex = -1;
	int listItemIndex = -1;
	std::optional<PreparedEditLeafSource> trimLeaf;
	int segmentIndex = -1;
	bool direct = false;
};

struct RichPageSliceContext {
	const std::vector<SelectableSegment> &segments;
	MarkdownArticleSelection selection;
	const Fn<std::optional<MarkdownArticleLeafPoint>(
		const PreparedEditLeafSource &source,
		MarkdownArticleSelectionPosition position,
		MarkdownArticleTextEdge edge)> &pointForDisplay;
	bool failed = false;
};

struct LeafTrimResult {
	bool startTrimmed = false;
	bool endTrimmed = false;
};

struct SelectedRichTableCell {
	int row = 0;
	int column = 0;
	int colspan = 1;
	int rowspan = 1;
	RichPage::TableCell cell;
};

enum class ContainerSlicePosition {
	Whole,
	Header,
	Children,
	Footer,
};

[[nodiscard]] bool SegmentContributesToSelection(
		const SelectableSegment &segment,
		MarkdownArticleSelection selection) {
	if (segment.isTextLeaf()) {
		const auto text = BaseTextSelectionForSegment(segment, selection);
		return text && !text->empty();
	}
	return RangeSelectsWholeSegment(segment, selection);
}

[[nodiscard]] auto NormalizedContainerSteps(
		const PreparedEditBlockContainerPath &container)
-> std::vector<PreparedEditBlockContainerStep> {
	auto first = 0;
	for (auto i = 0, count = int(container.steps.size()); i != count; ++i) {
		if (container.steps[i].kind == PreparedEditBlockContainerKind::Root) {
			first = i + 1;
		}
	}
	return std::vector<PreparedEditBlockContainerStep>(
		container.steps.begin() + first,
		container.steps.end());
}

[[nodiscard]] auto ResolveRichPageSliceEndpoint(
		const RichPage &page,
		const SelectableSegment &segment)
-> std::optional<RichPageSliceEndpoint> {
	if (!segment.block) {
		return std::nullopt;
	}
	auto leafSource = std::optional<PreparedEditLeafSource>();
	if (segment.cell && segment.cell->editLeaf) {
		leafSource = segment.cell->editLeaf;
	} else if (segment.block->editLeaf) {
		leafSource = segment.block->editLeaf;
	}
	auto path = std::optional<PreparedEditBlockPath>();
	if (leafSource) {
		path = leafSource->block;
	} else if (segment.block->editListItem) {
		path = segment.block->editListItem->block;
	} else if (segment.block->editBlock) {
		path = segment.block->editBlock->path;
	}
	if (!path) {
		return std::nullopt;
	}
	auto steps = NormalizedContainerSteps(path->container);
	const auto *blocks = &page.blocks;
	for (const auto &step : steps) {
		if (step.blockIndex < 0 || step.blockIndex >= int(blocks->size())) {
			return std::nullopt;
		}
		const auto &block = (*blocks)[step.blockIndex];
		if (step.kind == PreparedEditBlockContainerKind::BlockChildren) {
			blocks = &block.blocks;
		} else if (step.kind
			== PreparedEditBlockContainerKind::ListItemChildren) {
			if (block.kind != RichPage::BlockKind::List
				|| step.listItemIndex < 0
				|| step.listItemIndex >= int(block.listItems.size())) {
				return std::nullopt;
			}
			blocks = &block.listItems[step.listItemIndex].blocks;
		} else {
			return std::nullopt;
		}
	}
	if (path->index < 0 || path->index >= int(blocks->size())) {
		return std::nullopt;
	}
	const auto &targetBlock = (*blocks)[path->index];
	auto result = RichPageSliceEndpoint();
	result.steps = std::move(steps);
	result.blockIndex = path->index;
	result.segmentIndex = segment.index;
	if (leafSource && leafSource->kind == PreparedEditLeafKind::ListItemText) {
		if (targetBlock.kind != RichPage::BlockKind::List
			|| leafSource->listItemIndex < 0
			|| leafSource->listItemIndex
				>= int(targetBlock.listItems.size())) {
			return std::nullopt;
		}
		result.listItemIndex = leafSource->listItemIndex;
	} else if (!leafSource && segment.block->editListItem) {
		const auto itemIndex = segment.block->editListItem->listItemIndex;
		if (targetBlock.kind != RichPage::BlockKind::List
			|| itemIndex < 0
			|| itemIndex >= int(targetBlock.listItems.size())) {
			return std::nullopt;
		}
		result.listItemIndex = itemIndex;
	} else if (leafSource
		&& leafSource->kind == PreparedEditLeafKind::TableCellText) {
		if (targetBlock.kind != RichPage::BlockKind::Table
			|| leafSource->tableRowIndex < 0
			|| leafSource->tableRowIndex
				>= int(targetBlock.tableRows.size())) {
			return std::nullopt;
		}
		const auto &row = targetBlock.tableRows[leafSource->tableRowIndex];
		if (leafSource->tableCellIndex < 0
			|| leafSource->tableCellIndex >= int(row.cells.size())) {
			return std::nullopt;
		}
	}
	const auto textLeaf = leafSource
		&& (segment.kind == SelectableSegmentKind::TextLeaf)
		&& (leafSource->kind == PreparedEditLeafKind::BlockText
			|| leafSource->kind == PreparedEditLeafKind::BlockCaption
			|| leafSource->kind == PreparedEditLeafKind::ListItemText
			|| leafSource->kind == PreparedEditLeafKind::TableCellText);
	const auto codeLeaf = leafSource
		&& (segment.kind == SelectableSegmentKind::CodeBlock)
		&& (leafSource->kind == PreparedEditLeafKind::BlockText);
	if (textLeaf || codeLeaf) {
		result.trimLeaf = *leafSource;
	}
	return result;
}

[[nodiscard]] std::optional<TextWithEntities> RichPageSliceButtonLabel(
		const TextWithEntities &text,
		int position) {
	auto result = Ui::Text::Mid(text, position, 1);
	if (!TextHasInlineLinkButton(result)) {
		return std::nullopt;
	}
	ExpandInlineLinkButtons(&result, RichButtonLabelDates::Keep, nullptr);
	return result;
}

[[nodiscard]] bool CutRichPageSliceText(
		not_null<TextWithEntities*> target,
		const std::optional<MarkdownArticleLeafPoint> &start,
		const std::optional<MarkdownArticleLeafPoint> &end) {
	const auto size = int(target->text.size());
	auto from = start ? std::clamp(start->position, 0, size) : 0;
	auto till = end ? std::clamp(end->position, from, size) : size;
	const auto labelFrom = start ? std::max(start->labelOffset, 0) : 0;
	const auto labelTill = end ? end->labelOffset : -1;
	const auto sameLabel = (labelTill >= 0) && (from == till);
	auto head = tr::marked();
	auto tail = tr::marked();
	if (labelFrom > 0 && !sameLabel) {
		const auto label = RichPageSliceButtonLabel(*target, from);
		if (!label) {
			return false;
		}
		const auto length = int(label->text.size());
		head = Ui::Text::Mid(*label, std::min(labelFrom, length));
		++from;
	}
	if (labelTill >= 0) {
		const auto label = RichPageSliceButtonLabel(*target, till);
		if (!label) {
			return false;
		}
		const auto length = int(label->text.size());
		const auto partFrom = sameLabel ? std::min(labelFrom, length) : 0;
		const auto partTill = std::clamp(labelTill, partFrom, length);
		if (partTill - partFrom == length) {
			++till; // an end inside a label is at the start of its button
		} else if (partFrom < partTill) {
			tail = Ui::Text::Mid(*label, partFrom, partTill - partFrom);
		}
	}
	if (from > 0 || till < size) {
		if (from < till) {
			head.append(Ui::Text::Mid(*target, from, till - from));
		}
		head.append(std::move(tail));
		*target = std::move(head);
	}
	return true;
}

[[nodiscard]] auto PointForSliceDisplay(
		const RichPageSliceContext &ctx,
		const PreparedEditLeafSource &source,
		MarkdownArticleSelectionPosition position,
		MarkdownArticleTextEdge edge)
-> std::optional<MarkdownArticleLeafPoint> {
	const auto segment = FindSegment(&ctx.segments, position.segment);
	if (!segment) {
		return std::nullopt;
	}
	position.offset = std::clamp(
		position.offset,
		0,
		SegmentLength(*segment));
	return ctx.pointForDisplay
		? ctx.pointForDisplay(source, position, edge)
		: std::make_optional(MarkdownArticleLeafPoint{
			.leaf = source,
			.position = position.offset,
		});
}

[[nodiscard]] bool TrimSliceText(
		RichPageSliceContext &ctx,
		not_null<TextWithEntities*> target,
		const PreparedEditLeafSource *startLeaf,
		const PreparedEditLeafSource *endLeaf,
		LeafTrimResult *outTrimmed = nullptr) {
	if (!startLeaf && !endLeaf) {
		return true;
	}
	const auto startPoint = startLeaf
		? PointForSliceDisplay(
			ctx,
			*startLeaf,
			ctx.selection.from,
			MarkdownArticleTextEdge::Start)
		: std::nullopt;
	const auto endPoint = endLeaf
		? PointForSliceDisplay(
			ctx,
			*endLeaf,
			ctx.selection.to,
			MarkdownArticleTextEdge::End)
		: std::nullopt;
	if ((startLeaf && !startPoint) || (endLeaf && !endPoint)) {
		ctx.failed = true;
		return false;
	}
	if (!CutRichPageSliceText(target, startPoint, endPoint)) {
		ctx.failed = true;
		return false;
	}
	if (outTrimmed) {
		outTrimmed->startTrimmed = startPoint
			&& (startPoint->position > 0 || startPoint->labelOffset > 0);
		outTrimmed->endTrimmed = (endLeaf != nullptr);
	}
	return true;
}

[[nodiscard]] RichPage::Block MakeRichParagraphBlock(RichPage::RichText text) {
	auto result = RichPage::Block();
	result.kind = RichPage::BlockKind::Paragraph;
	result.text = std::move(text);
	return result;
}

[[nodiscard]] RichPage::Block BuildCroppedTableBlock(
		const RichPage::Block &origTable,
		const LaidOutBlock &laidOutTable,
		std::optional<RichPage::RichText> caption,
		std::vector<SelectedRichTableCell> selected) {
	auto minRow = std::numeric_limits<int>::max();
	auto maxRow = -1;
	auto minCol = std::numeric_limits<int>::max();
	auto maxCol = 0;
	for (const auto &entry : selected) {
		minRow = std::min(minRow, entry.row);
		maxRow = std::max(maxRow, entry.row);
		minCol = std::min(minCol, entry.column);
		maxCol = std::max(maxCol, entry.column + std::max(entry.colspan, 1));
	}
	const auto rowCount = maxRow - minRow + 1;
	const auto colCount = maxCol - minCol;
	auto result = RichPage::Block();
	result.kind = RichPage::BlockKind::Table;
	result.bordered = origTable.bordered;
	result.striped = origTable.striped;
	result.compact = origTable.compact;
	if (caption) {
		result.text = std::move(*caption);
	}
	if (rowCount <= 0 || colCount <= 0) {
		return result;
	}
	auto occupied = std::vector<std::vector<bool>>(
		rowCount,
		std::vector<bool>(colCount, false));
	auto origins = std::vector<std::vector<int>>(
		rowCount,
		std::vector<int>(colCount, -1));
	for (auto i = 0, count = int(selected.size()); i != count; ++i) {
		const auto r = selected[i].row - minRow;
		const auto c = selected[i].column - minCol;
		if (r >= 0 && r < rowCount && c >= 0 && c < colCount) {
			origins[r][c] = i;
		}
	}
	result.tableRows.reserve(rowCount);
	for (auto r = 0; r != rowCount; ++r) {
		auto row = RichPage::TableRow();
		const auto origRowIndex = minRow + r;
		const auto rowHeader = (origRowIndex >= 0
			&& origRowIndex < int(laidOutTable.tableRows.size())
			&& laidOutTable.tableRows[origRowIndex].header);
		for (auto c = 0; c != colCount; ++c) {
			if (occupied[r][c]) {
				continue;
			}
			const auto index = origins[r][c];
			if (index >= 0) {
				auto &entry = selected[index];
				auto cell = std::move(entry.cell);
				const auto colspan = std::clamp(
					entry.colspan,
					1,
					colCount - c);
				const auto rowspan = std::clamp(
					entry.rowspan,
					1,
					rowCount - r);
				cell.colspan = colspan;
				cell.rowspan = rowspan;
				for (auto dr = 0; dr != rowspan; ++dr) {
					for (auto dc = 0; dc != colspan; ++dc) {
						occupied[r + dr][c + dc] = true;
					}
				}
				row.cells.push_back(std::move(cell));
			} else {
				auto emptyCell = RichPage::TableCell();
				emptyCell.header = rowHeader;
				occupied[r][c] = true;
				row.cells.push_back(std::move(emptyCell));
			}
		}
		result.tableRows.push_back(std::move(row));
	}
	return result;
}

[[nodiscard]] bool RichPageSliceFlowBlockEmpty(
		const RichPage::Block &block,
		bool trimmed) {
	const auto flow = (block.kind == RichPage::BlockKind::Paragraph)
		|| (block.kind == RichPage::BlockKind::Heading)
		|| (block.kind == RichPage::BlockKind::Footer)
		|| (block.kind == RichPage::BlockKind::Thinking)
		|| (block.kind == RichPage::BlockKind::Code);
	return flow && trimmed && block.text.text.text.isEmpty();
}

[[nodiscard]] std::vector<RichPage::Block> SliceRichPageBlocks(
	const std::vector<RichPage::Block> &blocks,
	int depth,
	const RichPageSliceEndpoint *start,
	const RichPageSliceEndpoint *end,
	RichPageSliceContext &ctx);

[[nodiscard]] int EndpointBlockIndexAt(
		const RichPageSliceEndpoint &endpoint,
		int depth) {
	return (depth < int(endpoint.steps.size()))
		? endpoint.steps[depth].blockIndex
		: endpoint.blockIndex;
}

[[nodiscard]] const PreparedEditLeafSource *DirectLeafOfKind(
		const RichPageSliceEndpoint *endpoint,
		int depth,
		PreparedEditLeafKind kind) {
	return (endpoint
		&& endpoint->direct
		&& (depth == int(endpoint->steps.size()))
		&& endpoint->trimLeaf
		&& (endpoint->trimLeaf->kind == kind))
		? &*endpoint->trimLeaf
		: nullptr;
}

[[nodiscard]] ContainerSlicePosition ResolveContainerSlicePosition(
		const RichPageSliceEndpoint *endpoint,
		int depth) {
	if (!endpoint) {
		return ContainerSlicePosition::Whole;
	}
	if (depth < int(endpoint->steps.size())) {
		return (endpoint->steps[depth].kind
			== PreparedEditBlockContainerKind::BlockChildren)
			? ContainerSlicePosition::Children
			: ContainerSlicePosition::Whole;
	}
	if (endpoint->trimLeaf) {
		if (endpoint->trimLeaf->kind == PreparedEditLeafKind::BlockText) {
			return ContainerSlicePosition::Header;
		} else if (endpoint->trimLeaf->kind
			== PreparedEditLeafKind::BlockCaption) {
			return ContainerSlicePosition::Footer;
		}
	}
	return ContainerSlicePosition::Whole;
}

[[nodiscard]] std::vector<RichPage::Block> SliceRichPageTableBlock(
		const RichPage::Block &origTable,
		const RichPageSliceEndpoint *start,
		const RichPageSliceEndpoint *end,
		RichPageSliceContext &ctx) {
	const auto sampleIndex = start
		? start->segmentIndex
		: end
		? end->segmentIndex
		: -1;
	const auto sample = FindSegment(&ctx.segments, sampleIndex);
	const auto laidOutTable = (sample
		&& sample->block
		&& sample->block->kind == PreparedBlockKind::Table)
		? sample->block
		: nullptr;
	if (!laidOutTable) {
		return { origTable };
	}
	const auto selectionState = PaintSelectionState{
		.segments = &ctx.segments,
		.selection = ctx.selection,
	};
	if (laidOutTable->segmentIndex >= 0
		&& TableSegmentSelected(selectionState, laidOutTable->segmentIndex)) {
		return { origTable };
	}
	auto caption = std::optional<RichPage::RichText>();
	const auto captionIndex = laidOutTable->secondarySegmentIndex;
	if (const auto captionSegment = FindSegment(&ctx.segments, captionIndex)) {
		const auto captionSelection = BaseTextSelectionForSegment(
			*captionSegment,
			ctx.selection);
		if (captionSelection && !captionSelection->empty()) {
			auto text = origTable.text;
			const auto startLeaf = (start
				&& start->direct
				&& start->segmentIndex == captionIndex
				&& start->trimLeaf
				&& start->trimLeaf->kind == PreparedEditLeafKind::BlockText)
				? &*start->trimLeaf
				: nullptr;
			const auto endLeaf = (end
				&& end->direct
				&& end->segmentIndex == captionIndex
				&& end->trimLeaf
				&& end->trimLeaf->kind == PreparedEditLeafKind::BlockText)
				? &*end->trimLeaf
				: nullptr;
			auto trimmed = LeafTrimResult();
			if (!TrimSliceText(
					ctx,
					&text.text,
					startLeaf,
					endLeaf,
					&trimmed)) {
				return {};
			}
			if (!((trimmed.startTrimmed || trimmed.endTrimmed)
				&& text.text.text.isEmpty())) {
				caption = std::move(text);
			}
		}
	}
	const auto cellRange = ResolveSelectedTableCellRange(
		*laidOutTable,
		ctx.segments,
		ctx.selection);
	auto selected = std::vector<SelectedRichTableCell>();
	auto singleCellTrimmed = false;
	if (!cellRange.empty()) {
		for (auto rowIndex = 0, rowCount = int(laidOutTable->tableRows.size());
			rowIndex != rowCount;
			++rowIndex) {
			const auto &laidOutRow = laidOutTable->tableRows[rowIndex];
			for (auto cellIndex = 0, cellCount = int(laidOutRow.cells.size());
				cellIndex != cellCount;
				++cellIndex) {
				const auto &laidOutCell = laidOutRow.cells[cellIndex];
				if (laidOutCell.segmentIndex < cellRange.fromSegment
					|| laidOutCell.segmentIndex > cellRange.toSegment) {
					continue;
				}
				auto origRow = rowIndex;
				auto origCell = cellIndex;
				if (laidOutCell.editLeaf
					&& laidOutCell.editLeaf->kind
						== PreparedEditLeafKind::TableCellText) {
					origRow = laidOutCell.editLeaf->tableRowIndex;
					origCell = laidOutCell.editLeaf->tableCellIndex;
				}
				if (origRow < 0
					|| origRow >= int(origTable.tableRows.size())) {
					continue;
				}
				const auto &sourceRow = origTable.tableRows[origRow];
				if (origCell < 0
					|| origCell >= int(sourceRow.cells.size())) {
					continue;
				}
				auto copy = sourceRow.cells[origCell];
				const auto startLeaf = (start
					&& start->direct
					&& start->segmentIndex == laidOutCell.segmentIndex
					&& laidOutCell.editLeaf)
					? &*laidOutCell.editLeaf
					: nullptr;
				const auto endLeaf = (end
					&& end->direct
					&& end->segmentIndex == laidOutCell.segmentIndex
					&& laidOutCell.editLeaf)
					? &*laidOutCell.editLeaf
					: nullptr;
				auto trimmed = LeafTrimResult();
				if (!TrimSliceText(
						ctx,
						&copy.text.text,
						startLeaf,
						endLeaf,
						&trimmed)) {
					return {};
				}
				if (trimmed.startTrimmed || trimmed.endTrimmed) {
					singleCellTrimmed = true;
				}
				selected.push_back({
					.row = origRow,
					.column = laidOutCell.column,
					.colspan = std::max(laidOutCell.colspan, 1),
					.rowspan = std::max(laidOutCell.rowspan, 1),
					.cell = std::move(copy),
				});
			}
		}
	}
	if (selected.empty()) {
		if (caption) {
			return { MakeRichParagraphBlock(std::move(*caption)) };
		}
		return {};
	}
	if (selected.size() == 1) {
		auto result = std::vector<RichPage::Block>();
		if (caption) {
			result.push_back(MakeRichParagraphBlock(std::move(*caption)));
		}
		auto text = std::move(selected.front().cell.text);
		if (!(singleCellTrimmed && text.text.text.isEmpty())) {
			result.push_back(MakeRichParagraphBlock(std::move(text)));
		}
		return result;
	}
	return {
		BuildCroppedTableBlock(
			origTable,
			*laidOutTable,
			std::move(caption),
			std::move(selected)),
	};
}

[[nodiscard]] std::vector<RichPage::Block> SliceRichPageListBlock(
		const RichPage::Block &origList,
		int depth,
		const RichPageSliceEndpoint *start,
		const RichPageSliceEndpoint *end,
		RichPageSliceContext &ctx) {
	const auto itemCount = int(origList.listItems.size());
	if (itemCount <= 0) {
		return {};
	}
	auto firstItem = 0;
	auto startInsideChildren = false;
	auto startIsItemText = false;
	if (start) {
		if (depth < int(start->steps.size())) {
			if (start->steps[depth].kind
				!= PreparedEditBlockContainerKind::ListItemChildren) {
				ctx.failed = true;
				return {};
			}
			firstItem = start->steps[depth].listItemIndex;
			startInsideChildren = true;
		} else if (start->listItemIndex >= 0) {
			firstItem = start->listItemIndex;
			startIsItemText = true;
		}
	}
	auto lastItem = itemCount - 1;
	auto endInsideChildren = false;
	auto endIsItemText = false;
	if (end) {
		if (depth < int(end->steps.size())) {
			if (end->steps[depth].kind
				!= PreparedEditBlockContainerKind::ListItemChildren) {
				ctx.failed = true;
				return {};
			}
			lastItem = end->steps[depth].listItemIndex;
			endInsideChildren = true;
		} else if (end->listItemIndex >= 0) {
			lastItem = end->listItemIndex;
			endIsItemText = true;
		}
	}
	if (firstItem < 0
		|| lastItem >= itemCount
		|| firstItem > lastItem) {
		ctx.failed = true;
		return {};
	}
	auto hoistedPrefix = std::vector<RichPage::Block>();
	auto keptItems = std::vector<RichPage::ListItem>();
	keptItems.reserve(lastItem - firstItem + 1);
	for (auto j = firstItem; j <= lastItem; ++j) {
		const auto isStartItem = (start != nullptr) && (j == firstItem);
		const auto isEndItem = (end != nullptr) && (j == lastItem);
		if (!isStartItem && !isEndItem) {
			keptItems.push_back(origList.listItems[j]);
			continue;
		}
		auto item = origList.listItems[j];
		const auto skipItemText = isStartItem && startInsideChildren;
		auto trimmed = LeafTrimResult();
		if (skipItemText) {
			item.text = {};
		} else {
			const auto startLeaf = (isStartItem && startIsItemText)
				? DirectLeafOfKind(
					start,
					depth,
					PreparedEditLeafKind::ListItemText)
				: nullptr;
			const auto endLeaf = (isEndItem && endIsItemText)
				? DirectLeafOfKind(
					end,
					depth,
					PreparedEditLeafKind::ListItemText)
				: nullptr;
			if (!TrimSliceText(
					ctx,
					&item.text.text,
					startLeaf,
					endLeaf,
					&trimmed)) {
				return {};
			}
		}
		if (isEndItem && endIsItemText) {
			item.blocks.clear();
		} else if ((isStartItem && startInsideChildren)
			|| (isEndItem && endInsideChildren)) {
			item.blocks = SliceRichPageBlocks(
				origList.listItems[j].blocks,
				depth + 1,
				(isStartItem && startInsideChildren) ? start : nullptr,
				(isEndItem && endInsideChildren) ? end : nullptr,
				ctx);
			if (ctx.failed) {
				return {};
			}
		}
		if (isStartItem
			&& (skipItemText
				|| (trimmed.startTrimmed && item.text.text.text.isEmpty()))) {
			hoistedPrefix.insert(
				hoistedPrefix.end(),
				std::make_move_iterator(item.blocks.begin()),
				std::make_move_iterator(item.blocks.end()));
			continue;
		}
		if (isEndItem
			&& item.blocks.empty()
			&& item.text.text.text.isEmpty()
			&& (trimmed.endTrimmed || endInsideChildren)) {
			continue;
		}
		keptItems.push_back(std::move(item));
	}
	if (!keptItems.empty()) {
		auto copy = origList;
		copy.listItems = std::move(keptItems);
		hoistedPrefix.push_back(std::move(copy));
	}
	return hoistedPrefix;
}

[[nodiscard]] std::vector<RichPage::Block> SliceRichPageContainerBlock(
		const RichPage::Block &origBlock,
		int depth,
		const RichPageSliceEndpoint *start,
		const RichPageSliceEndpoint *end,
		RichPageSliceContext &ctx) {
	const auto startPos = ResolveContainerSlicePosition(start, depth);
	const auto endPos = ResolveContainerSlicePosition(end, depth);
	if (startPos != ContainerSlicePosition::Whole
		&& endPos != ContainerSlicePosition::Whole
		&& int(startPos) > int(endPos)) {
		ctx.failed = true;
		return {};
	}
	auto copy = origBlock;
	auto textTrimmed = LeafTrimResult();
	const auto skipHeader = (startPos == ContainerSlicePosition::Children)
		|| (startPos == ContainerSlicePosition::Footer);
	if (skipHeader) {
		copy.text = {};
	} else {
		const auto startLeaf = (startPos == ContainerSlicePosition::Header)
			? DirectLeafOfKind(start, depth, PreparedEditLeafKind::BlockText)
			: nullptr;
		const auto endLeaf = (endPos == ContainerSlicePosition::Header)
			? DirectLeafOfKind(end, depth, PreparedEditLeafKind::BlockText)
			: nullptr;
		if (!TrimSliceText(
				ctx,
				&copy.text.text,
				startLeaf,
				endLeaf,
				&textTrimmed)) {
			return {};
		}
	}
	if (endPos == ContainerSlicePosition::Header
		|| startPos == ContainerSlicePosition::Footer) {
		copy.blocks.clear();
	} else if (!origBlock.blocks.empty()
		&& (startPos == ContainerSlicePosition::Children
			|| endPos == ContainerSlicePosition::Children)) {
		copy.blocks = SliceRichPageBlocks(
			origBlock.blocks,
			depth + 1,
			(startPos == ContainerSlicePosition::Children) ? start : nullptr,
			(endPos == ContainerSlicePosition::Children) ? end : nullptr,
			ctx);
		if (ctx.failed) {
			return {};
		}
	}
	if (endPos == ContainerSlicePosition::Header
		|| endPos == ContainerSlicePosition::Children) {
		copy.caption = {};
	} else {
		const auto startLeaf = (startPos == ContainerSlicePosition::Footer)
			? DirectLeafOfKind(
				start,
				depth,
				PreparedEditLeafKind::BlockCaption)
			: nullptr;
		const auto endLeaf = (endPos == ContainerSlicePosition::Footer)
			? DirectLeafOfKind(
				end,
				depth,
				PreparedEditLeafKind::BlockCaption)
			: nullptr;
		auto captionTrimmed = LeafTrimResult();
		if (!TrimSliceText(
				ctx,
				&copy.caption.text,
				startLeaf,
				endLeaf,
				&captionTrimmed)) {
			return {};
		}
		if ((captionTrimmed.startTrimmed || captionTrimmed.endTrimmed)
			&& copy.caption.text.text.isEmpty()
			&& startPos == ContainerSlicePosition::Footer) {
			copy.caption = {};
		}
	}
	if (origBlock.kind == RichPage::BlockKind::Details) {
		if (startPos == ContainerSlicePosition::Children
			|| (textTrimmed.startTrimmed && copy.text.text.text.isEmpty())) {
			return copy.blocks;
		}
		if (copy.text.text.text.isEmpty() && copy.blocks.empty()) {
			return {};
		}
	} else if (origBlock.kind == RichPage::BlockKind::Quote) {
		const auto bodyEmpty = origBlock.blocks.empty()
			? copy.text.text.text.isEmpty()
			: copy.blocks.empty();
		if (bodyEmpty && copy.caption.text.text.isEmpty()) {
			return {};
		}
	} else if (origBlock.kind == RichPage::BlockKind::EmbedPost) {
		if (startPos == ContainerSlicePosition::Children
			&& copy.blocks.empty()
			&& copy.caption.text.text.isEmpty()) {
			return {};
		}
	}
	return { std::move(copy) };
}

[[nodiscard]] std::vector<RichPage::Block> SliceRichPageBlock(
		const RichPage::Block &origBlock,
		int depth,
		const RichPageSliceEndpoint *start,
		const RichPageSliceEndpoint *end,
		RichPageSliceContext &ctx) {
	if (origBlock.kind == RichPage::BlockKind::List) {
		return SliceRichPageListBlock(origBlock, depth, start, end, ctx);
	}
	if (origBlock.kind == RichPage::BlockKind::Table) {
		return SliceRichPageTableBlock(origBlock, start, end, ctx);
	}
	if (origBlock.kind == RichPage::BlockKind::Quote
		|| origBlock.kind == RichPage::BlockKind::Details
		|| origBlock.kind == RichPage::BlockKind::EmbedPost) {
		return SliceRichPageContainerBlock(origBlock, depth, start, end, ctx);
	}
	auto copy = origBlock;
	const auto startText = DirectLeafOfKind(
		start,
		depth,
		PreparedEditLeafKind::BlockText);
	const auto endText = DirectLeafOfKind(
		end,
		depth,
		PreparedEditLeafKind::BlockText);
	auto textTrimmed = LeafTrimResult();
	if (!TrimSliceText(
			ctx,
			&copy.text.text,
			startText,
			endText,
			&textTrimmed)) {
		return {};
	}
	const auto startCaption = DirectLeafOfKind(
		start,
		depth,
		PreparedEditLeafKind::BlockCaption);
	const auto endCaption = DirectLeafOfKind(
		end,
		depth,
		PreparedEditLeafKind::BlockCaption);
	auto captionTrimmed = LeafTrimResult();
	if (!TrimSliceText(
			ctx,
			&copy.caption.text,
			startCaption,
			endCaption,
			&captionTrimmed)) {
		return {};
	}
	const auto startSegment = start
		? FindSegment(&ctx.segments, start->segmentIndex)
		: nullptr;
	const auto captionOnlyMedia = startSegment
		&& (startSegment->parentSegmentIndex >= 0)
		&& (depth == int(start->steps.size()))
		&& start->trimLeaf
		&& (start->trimLeaf->kind == PreparedEditLeafKind::BlockCaption);
	if (captionOnlyMedia) {
		if ((captionTrimmed.startTrimmed || captionTrimmed.endTrimmed)
			&& copy.caption.text.text.isEmpty()) {
			return {};
		}
		return { MakeRichParagraphBlock(std::move(copy.caption)) };
	}
	const auto endSegment = end
		? FindSegment(&ctx.segments, end->segmentIndex)
		: nullptr;
	const auto mediaWithoutCaption = endSegment
		&& endSegment->block
		&& (depth == int(end->steps.size()))
		&& (endSegment->index == endSegment->block->segmentIndex)
		&& (endSegment->block->secondarySegmentIndex >= 0)
		&& (endSegment->kind == SelectableSegmentKind::Photo
			|| endSegment->kind == SelectableSegmentKind::Media
			|| endSegment->kind == SelectableSegmentKind::Placeholder);
	if (mediaWithoutCaption) {
		copy.caption = {};
	}
	if (RichPageSliceFlowBlockEmpty(
		copy,
		textTrimmed.startTrimmed || textTrimmed.endTrimmed)) {
		return {};
	}
	return { std::move(copy) };
}

[[nodiscard]] std::vector<RichPage::Block> SliceRichPageBlocks(
		const std::vector<RichPage::Block> &blocks,
		int depth,
		const RichPageSliceEndpoint *start,
		const RichPageSliceEndpoint *end,
		RichPageSliceContext &ctx) {
	if (blocks.empty()) {
		return {};
	}
	const auto firstIdx = start ? EndpointBlockIndexAt(*start, depth) : 0;
	const auto lastIdx = end
		? EndpointBlockIndexAt(*end, depth)
		: int(blocks.size()) - 1;
	if (firstIdx < 0
		|| lastIdx >= int(blocks.size())
		|| firstIdx > lastIdx) {
		ctx.failed = true;
		return {};
	}
	auto result = std::vector<RichPage::Block>();
	result.reserve(lastIdx - firstIdx + 1);
	for (auto i = firstIdx; i <= lastIdx; ++i) {
		const auto *blockStart = (start && (i == firstIdx)) ? start : nullptr;
		const auto *blockEnd = (end && (i == lastIdx)) ? end : nullptr;
		if (!blockStart && !blockEnd) {
			result.push_back(blocks[i]);
			continue;
		}
		auto sliced = SliceRichPageBlock(
			blocks[i],
			depth,
			blockStart,
			blockEnd,
			ctx);
		if (ctx.failed) {
			return {};
		}
		result.insert(
			result.end(),
			std::make_move_iterator(sliced.begin()),
			std::make_move_iterator(sliced.end()));
	}
	return result;
}

[[nodiscard]] bool IndexInRange(int index, int from, int till) {
	return (index >= from) && (index < till);
}

[[nodiscard]] bool RangesIntersect(
		int firstFrom,
		int firstTill,
		int secondFrom,
		int secondTill) {
	return (firstFrom < secondTill) && (secondFrom < firstTill);
}

[[nodiscard]] const PreparedEditSelection *StructuralSelection(
		const PaintSelectionState &selectionState,
		PreparedEditSelectionKind kind) {
	if (!selectionState.hasStructuralSelection()) {
		return nullptr;
	}
	const auto selection = selectionState.structuralSelection;
	return (selection->kind == kind) ? selection : nullptr;
}

[[nodiscard]] bool ContainerHasPrefix(
		const PreparedEditBlockContainerPath &path,
		const PreparedEditBlockContainerPath &prefix) {
	if (path.steps.size() < prefix.steps.size()) {
		return false;
	}
	return std::equal(
		prefix.steps.begin(),
		prefix.steps.end(),
		path.steps.begin());
}

[[nodiscard]] bool PathInBlockRange(
		const PreparedEditBlockPath &path,
		const PreparedEditBlockRange &range) {
	if (path.container == range.container) {
		return IndexInRange(path.index, range.from, range.till);
	}
	if (!ContainerHasPrefix(path.container, range.container)
		|| (path.container.steps.size() <= range.container.steps.size())) {
		return false;
	}
	const auto &step = path.container.steps[range.container.steps.size()];
	return IndexInRange(step.blockIndex, range.from, range.till);
}

[[nodiscard]] bool PathInListItemRange(
		const PreparedEditBlockPath &path,
		const PreparedEditListItemRange &range) {
	if (!ContainerHasPrefix(path.container, range.block.container)
		|| (path.container.steps.size() <= range.block.container.steps.size())) {
		return false;
	}
	const auto &step = path.container.steps[range.block.container.steps.size()];
	return (step.kind == PreparedEditBlockContainerKind::ListItemChildren)
		&& (step.blockIndex == range.block.index)
		&& IndexInRange(step.listItemIndex, range.from, range.till);
}

[[nodiscard]] bool BlockSourceInStructuralSelection(
		const PreparedEditBlockSource &source,
		const PreparedEditSelection &selection) {
	switch (selection.kind) {
	case PreparedEditSelectionKind::Blocks:
		return PathInBlockRange(source.path, selection.blocks);
	case PreparedEditSelectionKind::ListItems:
		return PathInListItemRange(source.path, selection.listItems);
	case PreparedEditSelectionKind::TableRows:
	case PreparedEditSelectionKind::TableCells:
	case PreparedEditSelectionKind::None:
		return false;
	}
	return false;
}

[[nodiscard]] bool ListItemSourceInStructuralSelection(
		const PreparedEditListItemSource &source,
		const PreparedEditSelection &selection) {
	switch (selection.kind) {
	case PreparedEditSelectionKind::Blocks:
		return PathInBlockRange(source.block, selection.blocks);
	case PreparedEditSelectionKind::ListItems:
		return (source.block == selection.listItems.block)
			&& IndexInRange(
				source.listItemIndex,
				selection.listItems.from,
				selection.listItems.till);
	case PreparedEditSelectionKind::TableRows:
	case PreparedEditSelectionKind::TableCells:
	case PreparedEditSelectionKind::None:
		return false;
	}
	return false;
}

[[nodiscard]] bool LeafSourceInStructuralSelection(
		const PreparedEditLeafSource &source,
		const PreparedEditSelection &selection) {
	switch (selection.kind) {
	case PreparedEditSelectionKind::Blocks:
		return PathInBlockRange(source.block, selection.blocks);
	case PreparedEditSelectionKind::ListItems:
		return (source.kind == PreparedEditLeafKind::ListItemText)
			&& (source.block == selection.listItems.block)
			&& IndexInRange(
				source.listItemIndex,
				selection.listItems.from,
				selection.listItems.till);
	case PreparedEditSelectionKind::TableRows:
	case PreparedEditSelectionKind::TableCells:
	case PreparedEditSelectionKind::None:
		return false;
	}
	return false;
}

[[nodiscard]] bool BlockBelongsToStructuralSelection(
		const LaidOutBlock &block,
		const PreparedEditSelection &selection) {
	return (block.editListItem
		&& ListItemSourceInStructuralSelection(*block.editListItem, selection))
		|| (block.editBlock
			&& BlockSourceInStructuralSelection(*block.editBlock, selection))
		|| (block.editLeaf
			&& LeafSourceInStructuralSelection(*block.editLeaf, selection));
}

[[nodiscard]] bool WholeSegmentStructurallySelected(
		const SelectableSegment &segment,
		const PaintSelectionState &selectionState) {
	if (!selectionState.hasStructuralSelection() || !segment.block) {
		return false;
	}
	switch (segment.kind) {
	case SelectableSegmentKind::CodeBlock:
	case SelectableSegmentKind::DisplayMath:
	case SelectableSegmentKind::Table:
	case SelectableSegmentKind::Placeholder:
	case SelectableSegmentKind::Photo:
	case SelectableSegmentKind::Media:
	case SelectableSegmentKind::ButtonRow:
		return BlockBelongsToStructuralSelection(
			*segment.block,
			*selectionState.structuralSelection);
	case SelectableSegmentKind::TextLeaf:
		return false;
	}
	return false;
}

[[nodiscard]] std::optional<TextSelection> StructuralTextSelectionForSegment(
		const SelectableSegment &segment,
		const PaintSelectionState &selectionState) {
	if (!selectionState.hasStructuralSelection()
		|| !segment.isTextLeaf()
		|| !segment.block) {
		return std::nullopt;
	}
	switch (selectionState.structuralSelection->kind) {
	case PreparedEditSelectionKind::Blocks:
	case PreparedEditSelectionKind::ListItems:
		return BlockBelongsToStructuralSelection(
			*segment.block,
			*selectionState.structuralSelection)
			? std::make_optional(AllTextSelection)
			: std::nullopt;
	case PreparedEditSelectionKind::TableRows:
	case PreparedEditSelectionKind::TableCells:
	case PreparedEditSelectionKind::None:
		return std::nullopt;
	}
	return std::nullopt;
}

[[nodiscard]] std::optional<TextSelection> ResolveTextSelectionForSegment(
		const SelectableSegment &segment,
		const PaintSelectionState &selectionState,
		bool suppressStructuralSelection) {
	if (!selectionState.segments) {
		return std::nullopt;
	}
	if (segment.tableSegmentIndex >= 0
		&& TableSegmentSelected(selectionState, segment.tableSegmentIndex)) {
		return std::nullopt;
	}
	if (const auto structural = StructuralTextSelectionForSegment(
			segment,
			selectionState)) {
		return suppressStructuralSelection ? std::nullopt : structural;
	}
	return BaseTextSelectionForSegment(segment, selectionState.selection);
}

[[nodiscard]] TextForMimeData CopyTextForSelectedTableCells(
		const LaidOutBlock &block,
		const std::vector<SelectableSegment> &segments,
		MarkdownArticleSelection selection) {
	const auto normalized = NormalizeSelection(selection);
	const auto range = ResolveSelectedTableCellRange(
		block,
		segments,
		normalized);
	if (range.empty()) {
		return TextForMimeData();
	}
	auto result = TextForMimeData();
	auto anyRow = false;
	for (const auto &row : block.tableRows) {
		auto anyCellInRow = false;
		for (const auto &cell : row.cells) {
			if (cell.segmentIndex < range.fromSegment
				|| cell.segmentIndex > range.toSegment) {
				continue;
			}
			const auto segment = FindSegment(&segments, cell.segmentIndex);
			if (!segment) {
				continue;
			}
			if (!anyCellInRow) {
				if (anyRow) {
					result.append(u"\n"_q);
				}
				anyRow = true;
				anyCellInRow = true;
			} else {
				result.append(u"\t"_q);
			}
			const auto textSelection = BaseTextSelectionForSegment(
				*segment,
				normalized);
			if (textSelection && !textSelection->empty()) {
				result.append(TextForSegment(*segment, *textSelection));
			}
		}
	}
	return result;
}

[[nodiscard]] const LaidOutBlock *FindTableBlock(
		const std::vector<SelectableSegment> &segments,
		const PreparedEditBlockPath &path) {
	for (const auto &segment : segments) {
		if (!segment.block
			|| (segment.block->kind != PreparedBlockKind::Table)
			|| !segment.block->editBlock
			|| (segment.block->editBlock->path != path)) {
			continue;
		}
		return segment.block;
	}
	return nullptr;
}

[[nodiscard]] TextForMimeData TextForStructuralTableSelection(
		const std::vector<SelectableSegment> &segments,
		const PreparedEditSelection &selection) {
	switch (selection.kind) {
	case PreparedEditSelectionKind::TableRows: {
		const auto block = FindTableBlock(segments, selection.tableRows.block);
		return block
			? CopyTextForTableRange(
				*block,
				selection.tableRows.from,
				selection.tableRows.till,
				0,
				int(block->tableColumnWidths.size()))
			: TextForMimeData();
	}
	case PreparedEditSelectionKind::TableCells: {
		const auto block = FindTableBlock(segments, selection.tableCells.block);
		return block
			? CopyTextForTableRange(
				*block,
				selection.tableCells.rowFrom,
				selection.tableCells.rowTill,
				selection.tableCells.columnFrom,
				selection.tableCells.columnTill)
			: TextForMimeData();
	}
	case PreparedEditSelectionKind::Blocks:
	case PreparedEditSelectionKind::ListItems:
	case PreparedEditSelectionKind::None:
		return TextForMimeData();
	}
	return TextForMimeData();
}

[[nodiscard]] const style::TextStyle &HeadingTextStyle(
		int level,
		const style::Markdown &st) {
	switch (std::clamp(level, 1, 6)) {
	case 1: return st.heading1;
	case 2: return st.heading2;
	case 3: return st.heading3;
	case 4: return st.heading4;
	case 5: return st.heading5;
	case 6: return st.heading6;
	}
	return st.heading6;
}

[[nodiscard]] bool IsEmbedPostAuthorSegment(
		const SelectableSegment &segment) {
	return segment.block
		&& (segment.block->kind == PreparedBlockKind::EmbedPost)
		&& (segment.leaf == &segment.block->labelLeaf);
}

[[nodiscard]] bool IsEmbedPostDateSegment(
		const SelectableSegment &segment) {
	return segment.block
		&& (segment.block->kind == PreparedBlockKind::EmbedPost)
		&& (segment.leaf == &segment.block->subtitleLeaf);
}

} // namespace

int CompareSelectionPositions(
		MarkdownArticleSelectionPosition a,
		MarkdownArticleSelectionPosition b) {
	if (a.segment != b.segment) {
		return (a.segment < b.segment) ? -1 : 1;
	}
	if (a.offset != b.offset) {
		return (a.offset < b.offset) ? -1 : 1;
	}
	return 0;
}

MarkdownArticleSelection NormalizeSelection(
		MarkdownArticleSelection selection) {
	if (selection.empty()) {
		return {};
	}
	if (CompareSelectionPositions(selection.from, selection.to) > 0) {
		std::swap(selection.from, selection.to);
	}
	return selection;
}

MarkdownArticleSelectionEndpoint MakeSelectionEndpoint(
		const MarkdownArticleHitTestResult &result) {
	return {
		.segment = result.segmentIndex,
		.direct = result.direct,
	};
}

void CollectSelectableSegments(
		std::vector<LaidOutBlock> *blocks,
		std::vector<SelectableSegment> *segments) {
	if (!blocks) {
		return;
	}
	for (auto &block : *blocks) {
		block.segmentIndex = -1;
		block.secondarySegmentIndex = -1;
		block.tertiarySegmentIndex = -1;
		switch (block.kind) {
		case PreparedBlockKind::Paragraph:
		case PreparedBlockKind::Thinking:
		case PreparedBlockKind::Heading:
		case PreparedBlockKind::Details: {
			if (block.leaf.isEmpty() && block.textRect.isEmpty()) {
				break;
			}
			auto segment = SelectableSegment();
			segment.kind = SelectableSegmentKind::TextLeaf;
			segment.leaf = &block.leaf;
			segment.block = &block;
			segment.outerRect = (block.kind == PreparedBlockKind::Details)
				? block.headerRect
				: block.textRect;
			segment.textRect = block.textRect;
			segment.textWidth = block.textWidth;
			segment.align = block.flowTextAlign;
			segment.length = block.leaf.length() - block.skipBlockLength;
			block.segmentIndex = AddSelectableSegment(
				segments,
				std::move(segment));
		} break;
		case PreparedBlockKind::CodeBlock: {
			auto segment = SelectableSegment();
			segment.kind = SelectableSegmentKind::CodeBlock;
			segment.leaf = &block.leaf;
			segment.block = &block;
			segment.outerRect = block.outer;
			segment.textRect = block.textRect;
			segment.textWidth = block.textWidth;
			segment.length = block.leaf.length();
			block.segmentIndex = AddSelectableSegment(
				segments,
				std::move(segment));
		} break;
		case PreparedBlockKind::DisplayMath: {
			auto segment = SelectableSegment();
			segment.kind = SelectableSegmentKind::DisplayMath;
			segment.block = &block;
			segment.outerRect = block.visibleFormulaRect;
			segment.align = block.formulaAlign;
			segment.length = 1;
			block.segmentIndex = AddSelectableSegment(
				segments,
				std::move(segment));
		} break;
		case PreparedBlockKind::Table: {
			if (!block.textRect.isEmpty()) {
				auto textSegment = SelectableSegment();
				textSegment.kind = SelectableSegmentKind::TextLeaf;
				textSegment.leaf = &block.leaf;
				textSegment.block = &block;
				textSegment.outerRect = block.textRect;
				textSegment.textRect = block.textRect;
				textSegment.textWidth = block.textWidth;
				textSegment.align = block.flowTextAlign;
				textSegment.length = block.leaf.length();
				block.secondarySegmentIndex = AddSelectableSegment(
					segments,
					std::move(textSegment));
			}
			auto segment = SelectableSegment();
			segment.kind = SelectableSegmentKind::Table;
			segment.block = &block;
			segment.outerRect = block.visibleTableRect;
			segment.length = 1;
			block.segmentIndex = AddSelectableSegment(
				segments,
				std::move(segment));
			if (block.secondarySegmentIndex >= 0) {
				(*segments)[block.secondarySegmentIndex].parentSegmentIndex
					= block.segmentIndex;
			}
			for (auto &row : block.tableRows) {
				for (auto &cell : row.cells) {
					auto cellSegment = SelectableSegment();
					cellSegment.kind = SelectableSegmentKind::TextLeaf;
					cellSegment.leaf = &cell.leaf;
					cellSegment.block = &block;
					cellSegment.cell = &cell;
					cellSegment.outerRect = TableCellHitRect(block, cell);
					cellSegment.textRect = cell.textRect;
					cellSegment.textWidth = cell.textWidth;
					cellSegment.align = cell.align;
					cellSegment.length = cell.leaf.length();
					cellSegment.tableSegmentIndex = block.segmentIndex;
					cell.tableSegmentIndex = block.segmentIndex;
					cell.segmentIndex = AddSelectableSegment(
						segments,
						std::move(cellSegment));
				}
			}
		} break;
		case PreparedBlockKind::RelatedArticle:
		case PreparedBlockKind::Placeholder:
		case PreparedBlockKind::Photo:
		case PreparedBlockKind::Video:
		case PreparedBlockKind::Document:
		case PreparedBlockKind::Map:
		case PreparedBlockKind::Channel:
		case PreparedBlockKind::GroupedMedia: {
			auto segment = SelectableSegment();
			segment.kind = (block.kind == PreparedBlockKind::Photo)
				? SelectableSegmentKind::Photo
				: (block.kind == PreparedBlockKind::Placeholder)
				? SelectableSegmentKind::Placeholder
				: SelectableSegmentKind::Media;
			segment.block = &block;
			segment.outerRect = block.mediaRect;
			segment.length = 1;
			block.segmentIndex = AddSelectableSegment(
				segments,
				std::move(segment));
			if (!block.textRect.isEmpty()) {
				auto textSegment = SelectableSegment();
				textSegment.kind = SelectableSegmentKind::TextLeaf;
				textSegment.leaf = &block.leaf;
				textSegment.block = &block;
				textSegment.outerRect = block.textRect;
				textSegment.textRect = block.textRect;
				textSegment.textWidth = block.textWidth;
				textSegment.length = block.leaf.length();
				textSegment.parentSegmentIndex = block.segmentIndex;
				block.secondarySegmentIndex = AddSelectableSegment(
					segments,
					std::move(textSegment));
			}
		} break;
		case PreparedBlockKind::EmbedPost: {
			if (!block.labelRect.isEmpty() && !block.labelLeaf.isEmpty()) {
				auto authorSegment = SelectableSegment();
				authorSegment.kind = SelectableSegmentKind::TextLeaf;
				authorSegment.leaf = &block.labelLeaf;
				authorSegment.block = &block;
				authorSegment.outerRect = block.labelRect;
				authorSegment.textRect = block.labelRect;
				authorSegment.textWidth = block.labelWidth;
				authorSegment.length = block.labelLeaf.length();
				block.segmentIndex = AddSelectableSegment(
					segments,
					std::move(authorSegment));
			}
			if (!block.subtitleRect.isEmpty() && !block.subtitleLeaf.isEmpty()) {
				auto dateSegment = SelectableSegment();
				dateSegment.kind = SelectableSegmentKind::TextLeaf;
				dateSegment.leaf = &block.subtitleLeaf;
				dateSegment.block = &block;
				dateSegment.outerRect = block.subtitleRect;
				dateSegment.textRect = block.subtitleRect;
				dateSegment.textWidth = block.subtitleWidth;
				dateSegment.length = block.subtitleLeaf.length();
				block.secondarySegmentIndex = AddSelectableSegment(
					segments,
					std::move(dateSegment));
			}
			CollectSelectableSegments(&block.children, segments);
			if (!block.textRect.isEmpty() && !block.leaf.isEmpty()) {
				auto captionSegment = SelectableSegment();
				captionSegment.kind = SelectableSegmentKind::TextLeaf;
				captionSegment.leaf = &block.leaf;
				captionSegment.block = &block;
				captionSegment.outerRect = block.textRect;
				captionSegment.textRect = block.textRect;
				captionSegment.textWidth = block.textWidth;
				captionSegment.length = block.leaf.length();
				block.tertiarySegmentIndex = AddSelectableSegment(
					segments,
					std::move(captionSegment));
			}
			continue;
		}
		case PreparedBlockKind::ButtonRow: {
			auto segment = SelectableSegment();
			segment.kind = SelectableSegmentKind::ButtonRow;
			segment.block = &block;
			segment.outerRect = block.outer;
			segment.length = 1;
			block.segmentIndex = AddSelectableSegment(
				segments,
				std::move(segment));
		} break;
		case PreparedBlockKind::List:
		case PreparedBlockKind::ListItem:
		case PreparedBlockKind::Quote:
		case PreparedBlockKind::Rule:
			break;
		}
		CollectSelectableSegments(&block.children, segments);
	}
}

void RefreshScrollableSegmentRects(
		const std::vector<LaidOutBlock> &blocks,
		std::vector<SelectableSegment> *segments) {
	if (!segments) {
		return;
	}
	for (const auto &block : blocks) {
		RefreshScrollableSegmentRects(block, segments);
	}
}

void RefreshScrollableSegmentRects(
		const LaidOutBlock &block,
		std::vector<SelectableSegment> *segments) {
	if (!segments) {
		return;
	}
	const auto refreshIndex = [&](int index) {
		if (index < 0 || index >= int(segments->size())) {
			return;
		}
		RefreshBlockSegmentRect(block, &(*segments)[index]);
	};
	refreshIndex(block.segmentIndex);
	refreshIndex(block.secondarySegmentIndex);
	refreshIndex(block.tertiarySegmentIndex);
	if (block.kind == PreparedBlockKind::Table) {
		for (const auto &row : block.tableRows) {
			for (const auto &cell : row.cells) {
				if (cell.segmentIndex < 0
					|| cell.segmentIndex >= int(segments->size())) {
					continue;
				}
				auto &segment = (*segments)[cell.segmentIndex];
				segment.outerRect = TableCellHitRect(block, cell);
				segment.textRect = VisibleTextRect(
					cell.textRect,
					cell.outer);
			}
		}
	}
	RefreshScrollableSegmentRects(block.children, segments);
}

void CollectAnchors(
		const std::vector<LaidOutBlock> &blocks,
		std::vector<std::pair<QString, int>> *anchors) {
	if (!anchors) {
		return;
	}
	for (const auto &block : blocks) {
		if (!block.anchorId.isEmpty() || !block.anchorIds.empty()) {
			const auto top = !block.textRect.isEmpty()
				? block.textRect.top()
				: [&] {
					for (const auto &child : block.children) {
						if (child.outer.height() > 0) {
							return child.outer.top();
						}
					}
					return block.outer.top();
				}();
			if (!block.anchorId.isEmpty()) {
				anchors->push_back({ block.anchorId, top });
			}
			for (const auto &anchorId : block.anchorIds) {
				anchors->push_back({ anchorId, top });
			}
		}
		CollectAnchors(block.children, anchors);
	}
}

const SelectableSegment *FindSegment(
		const std::vector<SelectableSegment> *segments,
		int index) {
	if (!segments || index < 0 || index >= int(segments->size())) {
		return nullptr;
	}
	return &(*segments)[index];
}

int SegmentLength(const SelectableSegment &segment) {
	return std::max(segment.length, 0);
}

const style::TextStyle &TextStyleForSegment(
		const SelectableSegment &segment,
		const style::Markdown &st) {
	if (segment.cell) {
		return segment.cell->header
			? st.table.headerStyle
			: st.table.bodyStyle;
	} else if (IsEmbedPostAuthorSegment(segment)) {
		return st.embedPost.authorStyle;
	} else if (IsEmbedPostDateSegment(segment)) {
		return st.embedPost.dateStyle;
	} else if (segment.kind == SelectableSegmentKind::CodeBlock) {
		return st.code;
	} else if (segment.block && segment.block->quoteAuthor) {
		return st.quoteAuthorStyle;
	} else if (segment.block && segment.block->footer) {
		return st.footer;
	} else if (!segment.block) {
		return st.body;
	}
	switch (segment.block->kind) {
	case PreparedBlockKind::Details:
		return st.details.summaryStyle;
	case PreparedBlockKind::CodeBlock:
		return st.code;
	case PreparedBlockKind::Heading:
		return HeadingTextStyle(segment.block->headingLevel, st);
	default:
		return st.body;
	}
}

style::color TextColorForSegment(
		const SelectableSegment &segment,
		const style::Markdown &st) {
	if (IsEmbedPostAuthorSegment(segment)) {
		return st.embedPost.authorFg;
	} else if (IsEmbedPostDateSegment(segment)) {
		return st.embedPost.dateFg;
	} else if (segment.block
		&& (segment.block->kind == PreparedBlockKind::Thinking)) {
		return st.supplementaryTextColor;
	} else if (segment.kind == SelectableSegmentKind::CodeBlock
		|| (segment.block
			&& segment.block->kind == PreparedBlockKind::CodeBlock)) {
		return st.textPalette.monoFg;
	} else if (segment.block && segment.block->supplementary) {
		return st.supplementaryTextColor;
	}
	return st.textColor;
}

bool TableSegmentSelected(
		const PaintSelectionState &selectionState,
		int tableSegmentIndex) {
	if (!selectionState.segments || tableSegmentIndex < 0) {
		return false;
	}
	const auto table = FindSegment(
		selectionState.segments,
		tableSegmentIndex);
	if (!table) {
		return false;
	}
	if (selectionState.hasStructuralSelection()
		&& WholeSegmentStructurallySelected(*table, selectionState)) {
		return true;
	}
	const auto normalized = NormalizeSelection(selectionState.selection);
	if (normalized.empty()
		|| !RangeSelectsWholeSegment(*table, normalized)) {
		return false;
	}
	const auto captionSegment = table->block
		? table->block->secondarySegmentIndex
		: -1;
	if (captionSegment >= 0
		&& normalized.from.segment == captionSegment
		&& normalized.from.offset > 0) {
		return false;
	}
	const auto lastCellSegment = LastTableCellSegmentIndex(
		selectionState.segments,
		tableSegmentIndex);
	const auto spansWholeTable = (normalized.from.segment < tableSegmentIndex)
		&& (normalized.to.segment > lastCellSegment);
	const auto onlyTableSegment = (normalized.to.segment == tableSegmentIndex)
		|| (lastCellSegment == tableSegmentIndex);
	return spansWholeTable || onlyTableSegment;
}

bool StructuralBlockSelected(
		const PaintSelectionState &selectionState,
		const PreparedEditBlockSource &source) {
	const auto selection = StructuralSelection(
		selectionState,
		PreparedEditSelectionKind::Blocks);
	if (!selection) {
		return false;
	}
	const auto &range = selection->blocks;
	return (source.path.container == range.container)
		&& IndexInRange(source.path.index, range.from, range.till);
}

bool StructuralListItemSelected(
		const PaintSelectionState &selectionState,
		const PreparedEditListItemSource &source) {
	const auto selection = StructuralSelection(
		selectionState,
		PreparedEditSelectionKind::ListItems);
	if (!selection) {
		return false;
	}
	const auto &range = selection->listItems;
	return (source.block == range.block)
		&& IndexInRange(source.listItemIndex, range.from, range.till);
}

bool StructuralTableRowSelected(
		const PaintSelectionState &selectionState,
		const PreparedEditTableRowSource &source) {
	const auto selection = StructuralSelection(
		selectionState,
		PreparedEditSelectionKind::TableRows);
	if (!selection) {
		return false;
	}
	const auto &range = selection->tableRows;
	return (source.block == range.block)
		&& IndexInRange(source.tableRowIndex, range.from, range.till);
}

bool StructuralTableCellSelected(
		const PaintSelectionState &selectionState,
		const PreparedEditTableCellSource &source) {
	const auto selection = StructuralSelection(
		selectionState,
		PreparedEditSelectionKind::TableCells);
	if (!selection) {
		return false;
	}
	const auto &range = selection->tableCells;
	if (range.empty()
		|| source.tableRowIndex < 0
		|| source.column < 0
		|| source.colspan <= 0
		|| source.rowspan <= 0) {
		return false;
	}
	return (source.block == range.block)
		&& RangesIntersect(
			source.tableRowIndex,
			source.tableRowIndex + source.rowspan,
			range.rowFrom,
			range.rowTill)
		&& RangesIntersect(
			source.column,
			source.column + source.colspan,
			range.columnFrom,
			range.columnTill);
}

std::optional<TextSelection> TextSelectionForSegment(
		const SelectableSegment &segment,
		const PaintSelectionState &selectionState) {
	return ResolveTextSelectionForSegment(
		segment,
		selectionState,
		false);
}

std::optional<TextSelection> PaintTextSelectionForSegment(
		const SelectableSegment &segment,
		const PaintSelectionState &selectionState) {
	return ResolveTextSelectionForSegment(
		segment,
		selectionState,
		true);
}

std::optional<TextSelection> PaintTextSelectionForSegmentIndex(
		const PaintSelectionState &selectionState,
		int index) {
	const auto segment = FindSegment(selectionState.segments, index);
	return segment
		? PaintTextSelectionForSegment(*segment, selectionState)
		: std::nullopt;
}

PaintSearchSegmentRanges PaintSearchRangesForSegmentIndex(
		const PaintSelectionState &selectionState,
		const PaintSearchState &searchState,
		int index) {
	auto result = PaintSearchSegmentRanges();
	if (searchState.empty() || index < 0) {
		return result;
	}
	const auto segment = FindSegment(selectionState.segments, index);
	if (!segment || !segment->isTextLeaf()) {
		return result;
	}
	const auto length = std::min(
		SegmentLength(*segment),
		int(std::numeric_limits<uint16>::max()));
	const auto &matches = *searchState.matches;
	for (auto i = 0; i != int(matches.size()); ++i) {
		const auto &match = matches[i];
		if (match.segment > index) {
			break;
		} else if (match.segment != index) {
			continue;
		}
		const auto from = std::clamp(match.from, 0, length);
		const auto to = std::clamp(match.to, 0, length);
		if (from >= to) {
			continue;
		}
		const auto range = TextSelection(uint16(from), uint16(to));
		if (i == searchState.current) {
			result.current = range;
		} else {
			result.other.push_back(range);
		}
	}
	return result;
}

bool WholeSegmentSelected(
		const SelectableSegment &segment,
		const PaintSelectionState &selectionState) {
	if (!selectionState.segments || segment.isTextLeaf()) {
		return false;
	}
	if (WholeSegmentStructurallySelected(segment, selectionState)) {
		return true;
	}
	if (segment.kind == SelectableSegmentKind::Table) {
		return TableSegmentSelected(selectionState, segment.index);
	}
	return RangeSelectsWholeSegment(segment, selectionState.selection);
}

bool WholeSegmentSelected(
		const PaintSelectionState &selectionState,
		int index) {
	const auto segment = FindSegment(selectionState.segments, index);
	return segment
		? WholeSegmentSelected(*segment, selectionState)
		: false;
}

TextForMimeData TextForSegment(
		const SelectableSegment &segment,
		TextSelection selection) {
	switch (segment.kind) {
	case SelectableSegmentKind::TextLeaf:
		return segment.leaf
			? segment.leaf->toTextForMimeData(TextSelection(
				selection.from,
				uint16(std::min(int(selection.to), SegmentLength(segment)))))
			: TextForMimeData();
	case SelectableSegmentKind::CodeBlock:
		return segment.block
			? CopyTextForCodeBlock(*segment.block, selection)
			: TextForMimeData();
	case SelectableSegmentKind::DisplayMath:
		return segment.block
			? CopyTextForDisplayMath(*segment.block)
			: TextForMimeData();
	case SelectableSegmentKind::Table:
		return segment.block
			? CopyTextForTable(*segment.block)
			: TextForMimeData();
	case SelectableSegmentKind::Placeholder:
		return segment.block
			? CopyTextForPlaceholderBlock(*segment.block)
			: TextForMimeData();
	case SelectableSegmentKind::Photo:
		return segment.block
			? CopyTextForPhotoBlock(*segment.block)
			: TextForMimeData();
	case SelectableSegmentKind::Media:
		return segment.block
			? CopyTextForSingleMediaBlock(*segment.block)
			: TextForMimeData();
	case SelectableSegmentKind::ButtonRow:
		return segment.block
			? CopyTextForButtonRowBlock(*segment.block)
			: TextForMimeData();
	}
	return TextForMimeData();
}

TextForMimeData TextForSelectedSegments(
		const std::vector<SelectableSegment> &segments,
		MarkdownArticleSelection selection,
		const MarkdownArticleSelectionEndpoints *endpoints,
		const PreparedEditSelection *structuralSelection) {
	if (structuralSelection
		&& !structuralSelection->empty()
		&& (structuralSelection->kind == PreparedEditSelectionKind::TableRows
			|| structuralSelection->kind
				== PreparedEditSelectionKind::TableCells)) {
		return TextForStructuralTableSelection(segments, *structuralSelection);
	}
	if (selection.empty()
		&& (!structuralSelection || structuralSelection->empty())) {
		return TextForMimeData();
	}
	const auto selectionState = PaintSelectionState{
		.segments = &segments,
		.selection = selection,
		.endpoints = endpoints,
		.structuralSelection = structuralSelection,
	};
	auto pieces = std::vector<TextForMimeData>();
	for (const auto &segment : segments) {
		if (segment.isTextLeaf()) {
			if (segment.tableSegmentIndex >= 0) {
				const auto owner = FindSegment(
					&segments,
					segment.tableSegmentIndex);
				if (owner && owner->kind == SelectableSegmentKind::Table) {
					continue;
				}
			}
			if (segment.parentSegmentIndex >= 0) {
				const auto parent = FindSegment(
					&segments,
					segment.parentSegmentIndex);
				if (parent
					&& parent->kind == SelectableSegmentKind::Table
					&& WholeSegmentSelected(*parent, selectionState)) {
					continue;
				}
			}
			const auto textSelection = TextSelectionForSegment(
				segment,
				selectionState);
			if (textSelection && !textSelection->empty()) {
				auto text = TextForSegment(segment, *textSelection);
				if (!text.empty()) {
					pieces.push_back(std::move(text));
				}
			}
			continue;
		}
		if (segment.kind == SelectableSegmentKind::Table
			&& segment.block
			&& !WholeSegmentSelected(segment, selectionState)) {
			auto text = CopyTextForSelectedTableCells(
				*segment.block,
				segments,
				selection);
			if (!text.empty()) {
				pieces.push_back(std::move(text));
			}
			continue;
		}
		if (!WholeSegmentSelected(segment, selectionState)) {
			continue;
		}
		const auto separateCaption = segment.block
			&& (segment.block->secondarySegmentIndex >= 0)
			&& (segment.kind == SelectableSegmentKind::Photo
				|| segment.kind == SelectableSegmentKind::Media
				|| segment.kind == SelectableSegmentKind::Placeholder);
		auto text = separateCaption
			? CopyTextForMediaLabel(segment)
			: TextForSegment(segment);
		if (!text.empty()) {
			pieces.push_back(std::move(text));
		}
	}
	if (pieces.empty()) {
		return TextForMimeData();
	} else if (pieces.size() == 1) {
		return std::move(pieces.front());
	}
	auto result = TextForMimeData();
	for (auto i = 0, count = int(pieces.size()); i != count; ++i) {
		if (i) {
			result.append(u"\n"_q);
		}
		result.append(std::move(pieces[i]));
	}
	return result;
}

std::vector<RichPage::Block> RichPageBlocksForSelectedSegments(
		const RichPage &page,
		const std::vector<SelectableSegment> &segments,
		MarkdownArticleSelection selection,
		Fn<std::optional<MarkdownArticleLeafPoint>(
			const PreparedEditLeafSource &source,
			MarkdownArticleSelectionPosition position,
			MarkdownArticleTextEdge edge)> pointForDisplay) {
	selection = NormalizeSelection(selection);
	if (selection.empty() || page.blocks.empty()) {
		return {};
	}
	auto start = std::optional<RichPageSliceEndpoint>();
	for (auto i = selection.from.segment; i <= selection.to.segment; ++i) {
		const auto segment = FindSegment(&segments, i);
		if (!segment || !SegmentContributesToSelection(*segment, selection)) {
			continue;
		}
		auto resolved = ResolveRichPageSliceEndpoint(page, *segment);
		if (!resolved) {
			return {};
		}
		resolved->direct = (i == selection.from.segment);
		start = std::move(resolved);
		break;
	}
	auto end = std::optional<RichPageSliceEndpoint>();
	for (auto i = selection.to.segment; i >= selection.from.segment; --i) {
		const auto segment = FindSegment(&segments, i);
		if (!segment || !SegmentContributesToSelection(*segment, selection)) {
			continue;
		}
		auto resolved = ResolveRichPageSliceEndpoint(page, *segment);
		if (!resolved) {
			return {};
		}
		resolved->direct = (i == selection.to.segment);
		end = std::move(resolved);
		break;
	}
	if (!start || !end) {
		return {};
	}
	auto ctx = RichPageSliceContext{
		.segments = segments,
		.selection = selection,
		.pointForDisplay = pointForDisplay,
	};
	auto result = SliceRichPageBlocks(
		page.blocks,
		0,
		&*start,
		&*end,
		ctx);
	return ctx.failed ? std::vector<RichPage::Block>() : result;
}

} // namespace Iv::Markdown
