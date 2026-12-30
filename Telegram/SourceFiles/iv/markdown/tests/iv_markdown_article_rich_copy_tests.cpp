/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "iv/markdown/tests/iv_markdown_article_tests.h"
#include "iv/markdown/tests/iv_markdown_article_layout_tests.h"
#include "iv/markdown/iv_markdown_article_quote.h"
#include "iv/markdown/iv_markdown_article_selection.h"
#include "iv/markdown/iv_markdown_prepare_serialize.h"
#include "lang/lang_text_entity.h"

#include <algorithm>
#include <array>

namespace Iv::Markdown::Tests {
namespace {

struct ExpectedBlock {
	RichPage::BlockKind kind = RichPage::BlockKind::Paragraph;
	QString text;
	EntitiesInText entities;
	std::vector<QString> items;
	QString nested;
};

using SearchMatches = std::vector<MarkdownArticleSearchMatch>;

[[nodiscard]] RichPage::Block PageParagraph(TextWithEntities text) {
	auto result = RichPage::Block();
	result.kind = RichPage::BlockKind::Paragraph;
	result.text.text = std::move(text);
	return result;
}

[[nodiscard]] RichPage::Block HelloParagraph() {
	return PageParagraph({
		.text = u"Hello world"_q,
		.entities = {
			EntityInText(EntityType::Bold, 0, 5),
			EntityInText(EntityType::Italic, 6, 5),
		},
	});
}

[[nodiscard]] RichPage RichCopyPage() {
	auto result = RichPage();
	result.blocks.push_back(HelloParagraph());
	auto list = RichPage::Block();
	list.kind = RichPage::BlockKind::List;
	for (const auto &item : { u"One"_q, u"Two"_q, u"Three"_q }) {
		list.listItems.push_back({ .text = { .text = tr::marked(item) } });
	}
	result.blocks.push_back(std::move(list));
	auto quote = RichPage::Block();
	quote.kind = RichPage::BlockKind::Quote;
	quote.blocks.push_back(PageParagraph(tr::marked(u"Quoted"_q)));
	result.blocks.push_back(std::move(quote));
	result.blocks.push_back(PageParagraph(tr::marked(u"Tail"_q)));
	return result;
}

void SetTextBlock(
		LaidOutBlock &block,
		const QString &text,
		const PreparedEditLeafSource &source) {
	SetLeaf(block.leaf, text);
	block.editLeaf = source;
}

[[nodiscard]] Article RichCopyArticle() {
	auto result = Article();
	auto &blocks = result.blocks;
	blocks.resize(4);
	SetTextBlock(blocks[0], u"Hello world"_q, { .block = RootPath(0) });
	blocks[1].kind = PreparedBlockKind::List;
	blocks[1].children.resize(3);
	const auto items = std::array{ u"One"_q, u"Two"_q, u"Three"_q };
	for (auto i = 0; i != int(items.size()); ++i) {
		auto &item = blocks[1].children[i];
		item.kind = PreparedBlockKind::ListItem;
		const auto source = PreparedEditLeafSource{
			.kind = PreparedEditLeafKind::ListItemText,
			.block = RootPath(1),
			.listItemIndex = i,
		};
		SetTextBlock(item.children.emplace_back(), items[i], source);
	}
	blocks[2].kind = PreparedBlockKind::Quote;
	SetTextBlock(
		blocks[2].children.emplace_back(),
		u"Quoted"_q,
		{ .block = ChildPath(2, 0) });
	auto tail = PreparedEditLeafSource{ .block = RootPath(3) };
	tail.block.container.steps.push_back({
		.kind = PreparedEditBlockContainerKind::Root,
	});
	SetTextBlock(blocks[3], u"Tail"_q, tail);
	CollectSelectableSegments(&result.blocks, &result.segments);
	return result;
}

[[nodiscard]] Article SearchArticle() {
	auto result = Article();
	auto &blocks = result.blocks;
	blocks.resize(3);
	SetLeaf(blocks[0].leaf, u"Hello world"_q);
	SetLeaf(blocks[1].leaf, u"Second"_q);
	blocks[2].kind = PreparedBlockKind::DisplayMath;
	CollectSelectableSegments(&result.blocks, &result.segments);
	return result;
}

void ExpectBlock(
		Expect &expect,
		const QString &prefix,
		const RichPage::Block &block,
		const ExpectedBlock &wanted) {
	expect.number(prefix + u"kind"_q, int(block.kind), int(wanted.kind));
	expect.text(prefix + u"text"_q, block.text.text.text, wanted.text);
	expect.entities(
		prefix + u"entities"_q,
		block.text.text.entities,
		wanted.entities);
	const auto &items = block.listItems;
	const auto count = int(wanted.items.size());
	if (expect.number(prefix + u"items"_q, int(items.size()), count)) {
		for (auto i = 0; i != count; ++i) {
			expect.text(
				prefix + u"item %1"_q.arg(i),
				items[i].text.text.text,
				wanted.items[i]);
		}
	}
	const auto &nested = block.blocks;
	const auto nestedCount = wanted.nested.isEmpty() ? 0 : 1;
	if (expect.number(prefix + u"nested"_q, int(nested.size()), nestedCount)
		&& nestedCount > 0) {
		expect.text(
			prefix + u"nested text"_q,
			nested.front().text.text.text,
			wanted.nested);
	}
}

void ExpectBlocks(
		Expect &expect,
		const QString &what,
		const std::vector<RichPage::Block> &got,
		const std::vector<ExpectedBlock> &expected) {
	const auto count = int(expected.size());
	if (!expect.number(what + u" blocks"_q, int(got.size()), count)) {
		return;
	}
	for (auto i = 0; i != count; ++i) {
		const auto prefix = what + u" block %1 "_q.arg(i);
		ExpectBlock(expect, prefix, got[i], expected[i]);
	}
}

void ExpectSlice(
		Expect &expect,
		const QString &what,
		MarkdownArticleSelection selection,
		const std::vector<ExpectedBlock> &expected) {
	const auto page = RichCopyPage();
	const auto article = RichCopyArticle();
	ExpectBlocks(
		expect,
		what,
		RichPageBlocksForSelectedSegments(
			page,
			article.segments,
			selection),
		expected);
}

[[nodiscard]] Fn<QString()> RichCheck(
		MarkdownArticleSelection selection,
		std::vector<ExpectedBlock> expected) {
	return [=] {
		auto expect = Expect();
		ExpectSlice(expect, u"slice"_q, selection, expected);
		return expect.result();
	};
}

[[nodiscard]] QString SameLeafTrim() {
	const auto trimmed = std::vector<ExpectedBlock>{ {
		.text = u"lo wo"_q,
		.entities = {
			EntityInText(EntityType::Bold, 0, 2),
			EntityInText(EntityType::Italic, 3, 2),
		},
	} };
	auto expect = Expect();
	ExpectSlice(expect, u"forward"_q, { { 0, 3 }, { 0, 8 } }, trimmed);
	ExpectSlice(expect, u"reversed"_q, { { 0, 8 }, { 0, 3 } }, trimmed);
	return expect.result();
}

[[nodiscard]] QString UnresolvableFallback() {
	auto page = RichPage();
	page.blocks.push_back(HelloParagraph());
	auto article = Article();
	article.blocks.resize(2);
	SetTextBlock(
		article.blocks[0],
		u"Hello world"_q,
		{ .block = RootPath(0) });
	SetLeaf(article.blocks[1].leaf, u"Loose"_q);
	CollectSelectableSegments(&article.blocks, &article.segments);
	auto expect = Expect();
	if (!expect.number(u"segments"_q, int(article.segments.size()), 2)) {
		return expect.result();
	}
	ExpectBlocks(
		expect,
		u"slice"_q,
		RichPageBlocksForSelectedSegments(
			page,
			article.segments,
			{ { 0, 6 }, { 1, 3 } }),
		{});
	expect.copy(
		u"plain"_q,
		TextForSelectedSegments(
			article.segments,
			{ { 0, 6 }, { 1, 3 } },
			nullptr),
		u"world\nLoo"_q,
		{},
		{});
	return expect.result();
}

[[nodiscard]] QString Invalid() {
	const auto page = RichCopyPage();
	const auto article = RichCopyArticle();
	auto reversed = Article();
	reversed.blocks.resize(2);
	SetTextBlock(reversed.blocks[0], u"Late"_q, { .block = RootPath(3) });
	SetTextBlock(reversed.blocks[1], u"Early"_q, { .block = RootPath(1) });
	CollectSelectableSegments(&reversed.blocks, &reversed.segments);
	auto expect = Expect();
	ExpectBlocks(
		expect,
		u"collapsed"_q,
		RichPageBlocksForSelectedSegments(
			page,
			article.segments,
			{ { 1, 1 }, { 1, 1 } }),
		{});
	ExpectBlocks(
		expect,
		u"page without blocks"_q,
		RichPageBlocksForSelectedSegments(
			RichPage(),
			article.segments,
			{ { 0, 0 }, { 0, 5 } }),
		{});
	const auto reversedCount = int(reversed.segments.size());
	if (expect.number(u"reversed segments"_q, reversedCount, 2)) {
		ExpectBlocks(
			expect,
			u"reversed tops"_q,
			RichPageBlocksForSelectedSegments(
				page,
				reversed.segments,
				{ { 0, 0 }, { 1, 1 } }),
			{});
	}
	return expect.result();
}

[[nodiscard]] SearchMatches SortedMatches(
		Expect &expect,
		SearchMatches matches) {
	const auto bySegment = [](
			const MarkdownArticleSearchMatch &a,
			const MarkdownArticleSearchMatch &b) {
		return (a.segment < b.segment);
	};
	expect.flag(
		u"matches sorted by segment"_q,
		std::is_sorted(matches.begin(), matches.end(), bySegment),
		true);
	return matches;
}

[[nodiscard]] SearchMatches SearchFixtureMatches(Expect &expect) {
	auto matches = SearchMatches{
		{ .segment = 0, .from = 0, .to = 5 },
		{ .segment = 0, .from = 6, .to = 11 },
		{ .segment = 0, .from = 9, .to = 20 },
		{ .segment = 0, .from = 12, .to = 15 },
		{ .segment = 0, .from = 4, .to = 4 },
		{ .segment = 1, .from = 0, .to = 3 },
		{ .segment = 2, .from = 0, .to = 1 },
	};
	return SortedMatches(expect, std::move(matches));
}

void ExpectSearchRanges(
		Expect &expect,
		const QString &what,
		const PaintSearchSegmentRanges &got,
		std::optional<TextSelection> current,
		const std::vector<TextSelection> &other) {
	expect.selection(what + u" current"_q, got.current, current);
	const auto count = int(other.size());
	if (expect.number(what + u" other"_q, int(got.other.size()), count)) {
		for (auto i = 0; i != count; ++i) {
			expect.selection(
				what + u" other %1"_q.arg(i),
				got.other[i],
				other[i]);
		}
	}
}

[[nodiscard]] Fn<QString()> SearchCheck(
		int index,
		std::optional<TextSelection> current,
		std::vector<TextSelection> other) {
	return [=] {
		const auto article = SearchArticle();
		auto expect = Expect();
		const auto matches = SearchFixtureMatches(expect);
		ExpectSearchRanges(
			expect,
			u"segment %1"_q.arg(index),
			PaintSearchRangesForSegmentIndex(
				{ .segments = &article.segments },
				{ .matches = &matches, .current = 1 },
				index),
			current,
			other);
		return expect.result();
	};
}

[[nodiscard]] QString SearchNonTextAndInvalid() {
	const auto article = SearchArticle();
	const auto selection = PaintSelectionState{
		.segments = &article.segments,
	};
	const auto none = SearchMatches();
	auto expect = Expect();
	const auto matches = SearchFixtureMatches(expect);
	if (!expect.number(u"segments"_q, int(article.segments.size()), 3)) {
		return expect.result();
	}
	expect.number(
		u"segment 2 kind"_q,
		int(article.segments[2].kind),
		int(SelectableSegmentKind::DisplayMath));
	for (const auto index : { 2, 3, -1 }) {
		ExpectSearchRanges(
			expect,
			u"segment %1"_q.arg(index),
			PaintSearchRangesForSegmentIndex(
				selection,
				{ .matches = &matches, .current = 1 },
				index),
			std::nullopt,
			{});
	}
	ExpectSearchRanges(
		expect,
		u"empty matches"_q,
		PaintSearchRangesForSegmentIndex(
			selection,
			{ .matches = &none, .current = 1 },
			0),
		std::nullopt,
		{});
	ExpectSearchRanges(
		expect,
		u"null matches"_q,
		PaintSearchRangesForSegmentIndex(selection, { .current = 1 }, 0),
		std::nullopt,
		{});
	return expect.result();
}

[[nodiscard]] QString SearchUint16Cap() {
	const auto article = SearchArticle();
	auto expect = Expect();
	if (!expect.number(u"segments"_q, int(article.segments.size()), 3)) {
		return expect.result();
	}
	auto segments = article.segments;
	segments[0].length = 70000;
	auto capped = SearchMatches{
		{ .segment = 0, .from = 65530, .to = 69999 },
		{ .segment = 0, .from = 65535, .to = 65540 },
	};
	const auto matches = SortedMatches(expect, std::move(capped));
	ExpectSearchRanges(
		expect,
		u"segment 0"_q,
		PaintSearchRangesForSegmentIndex(
			{ .segments = &segments },
			{ .matches = &matches, .current = 0 },
			0),
		TextSelection(65530, 65535),
		{});
	return expect.result();
}

[[nodiscard]] PreparedEditBlockPath ListItemChildPath(
		PreparedEditBlockPath listPath,
		int listItemIndex,
		int childBlockIndex) {
	auto container = std::move(listPath.container);
	container.steps.push_back({
		.kind = PreparedEditBlockContainerKind::ListItemChildren,
		.blockIndex = listPath.index,
		.listItemIndex = listItemIndex,
	});
	return {
		.container = std::move(container),
		.index = childBlockIndex,
	};
}

[[nodiscard]] RichPage::Block MakeNestedListPageBlock(
		const std::vector<TextWithEntities> &items) {
	auto list = RichPage::Block();
	list.kind = RichPage::BlockKind::List;
	for (const auto &text : items) {
		list.listItems.push_back({ .text = { .text = text } });
	}
	return list;
}

struct NestedListFixture {
	RichPage page;
	Article article;
};

[[nodiscard]] NestedListFixture MakeNestedListFixture() {
	auto result = NestedListFixture();
	auto grandList = RichPage::Block();
	grandList.kind = RichPage::BlockKind::List;
	auto grandItem = RichPage::ListItem{
		.text = { .text = tr::marked(u"Grand"_q) },
	};
	auto deepList = MakeNestedListPageBlock({
		{
			.text = u"Deep leaf"_q,
			.entities = { EntityInText(EntityType::Bold, 0, 4) },
		},
	});
	auto midList = RichPage::Block();
	midList.kind = RichPage::BlockKind::List;
	midList.listItems.push_back({
		.text = { .text = tr::marked(u"Parent 1"_q) },
		.blocks = {
			MakeNestedListPageBlock({
				{
					.text = u"Child Alpha"_q,
					.entities = { EntityInText(EntityType::Italic, 6, 5) },
				},
				tr::marked(u"Child Beta"_q),
			}),
		},
	});
	midList.listItems.push_back({
		.text = { .text = tr::marked(u"Parent 2"_q) },
		.blocks = { std::move(deepList) },
	});
	grandItem.blocks.push_back(std::move(midList));
	grandList.listItems.push_back(std::move(grandItem));
	result.page.blocks.push_back(std::move(grandList));

	const auto grandPath = RootPath(0);
	const auto midPath = ListItemChildPath(grandPath, 0, 0);
	const auto childListPath = ListItemChildPath(midPath, 0, 0);
	const auto deepListPath = ListItemChildPath(midPath, 1, 0);

	auto &rootBlock = result.article.blocks.emplace_back();
	rootBlock.kind = PreparedBlockKind::List;
	auto &grandLaidOut = rootBlock.children.emplace_back();
	grandLaidOut.kind = PreparedBlockKind::ListItem;
	SetTextBlock(
		grandLaidOut.children.emplace_back(),
		u"Grand"_q,
		{
			.kind = PreparedEditLeafKind::ListItemText,
			.block = grandPath,
			.listItemIndex = 0,
		});

	auto &midLaidOut = grandLaidOut.children.emplace_back();
	midLaidOut.kind = PreparedBlockKind::List;

	auto &parent1 = midLaidOut.children.emplace_back();
	parent1.kind = PreparedBlockKind::ListItem;
	SetTextBlock(
		parent1.children.emplace_back(),
		u"Parent 1"_q,
		{
			.kind = PreparedEditLeafKind::ListItemText,
			.block = midPath,
			.listItemIndex = 0,
		});
	auto &childList = parent1.children.emplace_back();
	childList.kind = PreparedBlockKind::List;
	const auto childTexts = std::array{ u"Child Alpha"_q, u"Child Beta"_q };
	for (auto i = 0; i != int(childTexts.size()); ++i) {
		auto &childItem = childList.children.emplace_back();
		childItem.kind = PreparedBlockKind::ListItem;
		SetTextBlock(
			childItem.children.emplace_back(),
			childTexts[i],
			{
				.kind = PreparedEditLeafKind::ListItemText,
				.block = childListPath,
				.listItemIndex = i,
			});
	}

	auto &parent2 = midLaidOut.children.emplace_back();
	parent2.kind = PreparedBlockKind::ListItem;
	SetTextBlock(
		parent2.children.emplace_back(),
		u"Parent 2"_q,
		{
			.kind = PreparedEditLeafKind::ListItemText,
			.block = midPath,
			.listItemIndex = 1,
		});
	auto &deepLaidOut = parent2.children.emplace_back();
	deepLaidOut.kind = PreparedBlockKind::List;
	auto &deepItem = deepLaidOut.children.emplace_back();
	deepItem.kind = PreparedBlockKind::ListItem;
	SetTextBlock(
		deepItem.children.emplace_back(),
		u"Deep leaf"_q,
		{
			.kind = PreparedEditLeafKind::ListItemText,
			.block = deepListPath,
			.listItemIndex = 0,
		});

	CollectSelectableSegments(
		&result.article.blocks,
		&result.article.segments);
	return result;
}

[[nodiscard]] QString NestedListCases() {
	using Kind = RichPage::BlockKind;
	const auto fixture = MakeNestedListFixture();
	const auto &segments = fixture.article.segments;
	auto expect = Expect();
	if (!expect.number(u"segments"_q, int(segments.size()), 6)) {
		return expect.result();
	}
	{
		const auto sel = MarkdownArticleSelection{ { 2, 3 }, { 2, 9 } };
		const auto got = RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			sel);
		if (expect.number(u"single leaf blocks"_q, int(got.size()), 1)) {
			expect.number(
				u"single leaf kind"_q,
				int(got[0].kind),
				int(Kind::List));
			if (expect.number(
					u"single leaf items"_q,
					int(got[0].listItems.size()),
					1)) {
				expect.text(
					u"single leaf text"_q,
					got[0].listItems[0].text.text.text,
					u"ld Alp"_q);
				expect.entities(
					u"single leaf entities"_q,
					got[0].listItems[0].text.text.entities,
					{ EntityInText(EntityType::Italic, 3, 3) });
				expect.number(
					u"single leaf no nested"_q,
					int(got[0].listItems[0].blocks.size()),
					0);
			}
		}
		expect.copy(
			u"single leaf plain"_q,
			TextForSelectedSegments(segments, sel, nullptr),
			u"ld Alp"_q,
			{},
			{});
	}
	{
		const auto got = RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			{ { 5, 0 }, { 5, 6 } });
		if (expect.number(u"3-level blocks"_q, int(got.size()), 1)) {
			expect.number(u"3-level kind"_q, int(got[0].kind), int(Kind::List));
			if (expect.number(
					u"3-level items"_q,
					int(got[0].listItems.size()),
					1)) {
				expect.text(
					u"3-level text"_q,
					got[0].listItems[0].text.text.text,
					u"Deep l"_q);
				expect.entities(
					u"3-level entities"_q,
					got[0].listItems[0].text.text.entities,
					{ EntityInText(EntityType::Bold, 0, 4) });
			}
		}
	}
	{
		const auto got = RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			{ { 2, 6 }, { 3, 5 } });
		ExpectBlocks(
			expect,
			u"across children"_q,
			got,
			{ { .kind = Kind::List, .items = { u"Alpha"_q, u"Child"_q } } });
	}
	{
		const auto got = RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			{ { 1, 3 }, { 2, 5 } });
		if (expect.number(u"parent into child blocks"_q, int(got.size()), 1)) {
			expect.number(
				u"parent into child kind"_q,
				int(got[0].kind),
				int(Kind::List));
			if (expect.number(
					u"parent into child items"_q,
					int(got[0].listItems.size()),
					1)) {
				const auto &item = got[0].listItems[0];
				expect.text(
					u"parent into child parent text"_q,
					item.text.text.text,
					u"ent 1"_q);
				ExpectBlocks(
					expect,
					u"parent into child nested"_q,
					item.blocks,
					{ { .kind = Kind::List, .items = { u"Child"_q } } });
			}
		}
	}
	{
		const auto got = RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			{ { 3, 6 }, { 4, 6 } });
		ExpectBlocks(
			expect,
			u"child into sibling"_q,
			got,
			{
				{ .kind = Kind::List, .items = { u"Beta"_q } },
				{ .kind = Kind::List, .items = { u"Parent"_q } },
			});
		if (got.size() == 2 && !got[1].listItems.empty()) {
			expect.number(
				u"sibling unselected children dropped"_q,
				int(got[1].listItems[0].blocks.size()),
				0);
		}
	}
	return expect.result();
}

[[nodiscard]] QString NestedDetailsAndQuote() {
	using Kind = RichPage::BlockKind;
	auto page = RichPage();
	auto details = RichPage::Block();
	details.kind = Kind::Details;
	details.text.text = tr::marked(u"Summary"_q);
	details.blocks.push_back(PageParagraph(tr::marked(u"Body one"_q)));
	details.blocks.push_back(PageParagraph(tr::marked(u"Body two"_q)));
	page.blocks.push_back(std::move(details));
	auto quote = RichPage::Block();
	quote.kind = Kind::Quote;
	quote.blocks.push_back(PageParagraph(tr::marked(u"First line"_q)));
	quote.blocks.push_back(PageParagraph(tr::marked(u"Second line"_q)));
	quote.caption.text = tr::marked(u"Author"_q);
	page.blocks.push_back(std::move(quote));

	auto article = Article();
	article.blocks.resize(2);
	article.blocks[0].kind = PreparedBlockKind::Details;
	SetTextBlock(
		article.blocks[0],
		u"Summary"_q,
		{ .kind = PreparedEditLeafKind::BlockText, .block = RootPath(0) });
	SetTextBlock(
		article.blocks[0].children.emplace_back(),
		u"Body one"_q,
		{ .kind = PreparedEditLeafKind::BlockText, .block = ChildPath(0, 0) });
	SetTextBlock(
		article.blocks[0].children.emplace_back(),
		u"Body two"_q,
		{ .kind = PreparedEditLeafKind::BlockText, .block = ChildPath(0, 1) });

	article.blocks[1].kind = PreparedBlockKind::Quote;
	SetTextBlock(
		article.blocks[1].children.emplace_back(),
		u"First line"_q,
		{ .kind = PreparedEditLeafKind::BlockText, .block = ChildPath(1, 0) });
	SetTextBlock(
		article.blocks[1].children.emplace_back(),
		u"Second line"_q,
		{ .kind = PreparedEditLeafKind::BlockText, .block = ChildPath(1, 1) });
	SetTextBlock(
		article.blocks[1].children.emplace_back(),
		u"Author"_q,
		{
			.kind = PreparedEditLeafKind::BlockCaption,
			.block = RootPath(1),
		});
	CollectSelectableSegments(&article.blocks, &article.segments);

	auto expect = Expect();
	if (!expect.number(u"segments"_q, int(article.segments.size()), 6)) {
		return expect.result();
	}
	ExpectBlocks(
		expect,
		u"details body only"_q,
		RichPageBlocksForSelectedSegments(
			page,
			article.segments,
			{ { 1, 2 }, { 1, 6 } }),
		{ { .text = u"dy o"_q } });
	ExpectBlocks(
		expect,
		u"details summary into body"_q,
		RichPageBlocksForSelectedSegments(
			page,
			article.segments,
			{ { 0, 3 }, { 1, 4 } }),
		{ { .kind = Kind::Details, .text = u"mary"_q, .nested = u"Body"_q } });
	{
		const auto got = RichPageBlocksForSelectedSegments(
			page,
			article.segments,
			{ { 3, 2 }, { 3, 7 } });
		ExpectBlocks(
			expect,
			u"quote partial"_q,
			got,
			{ { .kind = Kind::Quote, .nested = u"rst l"_q } });
		if (!got.empty()) {
			expect.text(
				u"quote caption cleared"_q,
				got[0].caption.text.text,
				QString());
		}
	}
	{
		const auto got = RichPageBlocksForSelectedSegments(
			page,
			article.segments,
			{ { 4, 7 }, { 5, 4 } });
		ExpectBlocks(
			expect,
			u"quote to caption"_q,
			got,
			{ { .kind = Kind::Quote, .nested = u"line"_q } });
		if (!got.empty()) {
			expect.text(
				u"quote caption trimmed"_q,
				got[0].caption.text.text,
				u"Auth"_q);
		}
	}
	return expect.result();
}

[[nodiscard]] TextWithEntities TextWithInlineLinkButton(
		const QString &prefix,
		const QString &label,
		const QString &suffix) {
	auto text = tr::marked(prefix);
	const auto buttonPos = int(text.text.size());
	text.text.append(QChar(0xFFFC));
	const auto data = SerializeInlineTextObjectEntity({
		.kind = InlineTextObjectKind::Button,
		.data = InlineTextObjectButtonData{
			.label = tr::marked(label),
			.data = QByteArray("https://example.com"),
			.type = HistoryMessageMarkupButton::Type::Url,
			.link = true,
		},
	});
	text.entities.push_back(EntityInText(
		EntityType::CustomEmoji,
		buttonPos,
		1,
		data));
	text.text.append(suffix);
	return text;
}

[[nodiscard]] QString NestedInlineButtonAndDateOffset() {
	using Kind = RichPage::BlockKind;
	auto page = RichPage();
	auto outerList = RichPage::Block();
	outerList.kind = Kind::List;
	auto innerList = MakeNestedListPageBlock({
		TextWithInlineLinkButton(u"Go "_q, u"Click Me"_q, u" now"_q),
		tr::marked(u"Date 2026 end"_q),
	});
	outerList.listItems.push_back({
		.text = { .text = tr::marked(u"Outer"_q) },
		.blocks = { std::move(innerList) },
	});
	page.blocks.push_back(std::move(outerList));

	const auto outerPath = RootPath(0);
	const auto innerPath = ListItemChildPath(outerPath, 0, 0);
	auto article = Article();
	auto &outerBlock = article.blocks.emplace_back();
	outerBlock.kind = PreparedBlockKind::List;
	auto &outerItem = outerBlock.children.emplace_back();
	outerItem.kind = PreparedBlockKind::ListItem;
	SetTextBlock(
		outerItem.children.emplace_back(),
		u"Outer"_q,
		{
			.kind = PreparedEditLeafKind::ListItemText,
			.block = outerPath,
			.listItemIndex = 0,
		});
	auto &innerBlock = outerItem.children.emplace_back();
	innerBlock.kind = PreparedBlockKind::List;
	auto &btnItem = innerBlock.children.emplace_back();
	btnItem.kind = PreparedBlockKind::ListItem;
	SetTextBlock(
		btnItem.children.emplace_back(),
		u"Go Click Me now"_q,
		{
			.kind = PreparedEditLeafKind::ListItemText,
			.block = innerPath,
			.listItemIndex = 0,
		});
	auto &dateItem = innerBlock.children.emplace_back();
	dateItem.kind = PreparedBlockKind::ListItem;
	SetTextBlock(
		dateItem.children.emplace_back(),
		u"Date Dec 30, 2026 end"_q,
		{
			.kind = PreparedEditLeafKind::ListItemText,
			.block = innerPath,
			.listItemIndex = 1,
		});
	CollectSelectableSegments(&article.blocks, &article.segments);

	auto expect = Expect();
	if (!expect.number(u"segments"_q, int(article.segments.size()), 3)) {
		return expect.result();
	}
	{
		auto calls = 0;
		const auto got = RichPageBlocksForSelectedSegments(
			page,
			article.segments,
			{ { 1, 4 }, { 1, 8 } },
			[&](
					const PreparedEditLeafSource &source,
					MarkdownArticleSelectionPosition position,
					MarkdownArticleTextEdge)
			-> std::optional<MarkdownArticleLeafPoint> {
				++calls;
				return MarkdownArticleLeafPoint{
					.leaf = source,
					.position = 3,
					.labelOffset = position.offset - 3,
				};
			});
		expect.number(u"button mapper calls"_q, calls, 2);
		ExpectBlocks(
			expect,
			u"nested same button label"_q,
			got,
			{ { .kind = Kind::List, .items = { u"lick"_q } } });
	}
	{
		const auto got = RichPageBlocksForSelectedSegments(
			page,
			article.segments,
			{ { 2, 18 }, { 2, 21 } },
			[](
					const PreparedEditLeafSource &source,
					MarkdownArticleSelectionPosition position,
					MarkdownArticleTextEdge)
			-> std::optional<MarkdownArticleLeafPoint> {
				const auto shifted = (position.offset >= 17)
					? (position.offset - 8)
					: position.offset;
				return MarkdownArticleLeafPoint{
					.leaf = source,
					.position = shifted,
				};
			});
		ExpectBlocks(
			expect,
			u"nested date shift"_q,
			got,
			{ { .kind = Kind::List, .items = { u"end"_q } } });
	}
	return expect.result();
}

struct TableRichFixture {
	RichPage page;
	Article article;
};

[[nodiscard]] TableRichFixture MakeTableRichFixture(bool withCaption) {
	using Kind = RichPage::BlockKind;
	auto result = TableRichFixture();
	result.page.blocks.push_back(PageParagraph(tr::marked(u"Before"_q)));

	auto tableBlock = RichPage::Block();
	tableBlock.kind = Kind::Table;
	tableBlock.bordered = true;
	if (withCaption) {
		tableBlock.text.text = tr::marked(u"Caption"_q);
	}
	tableBlock.tableRows.resize(4);
	tableBlock.tableRows[0].cells.push_back({
		.text = { .text = {
			.text = u"Alpha"_q,
			.entities = { EntityInText(EntityType::Bold, 0, 5) },
		} },
		.header = true,
	});
	tableBlock.tableRows[0].cells.push_back({ .header = true });
	tableBlock.tableRows[0].cells.push_back({
		.text = { .text = tr::marked(u"Gamma"_q) },
		.header = true,
	});
	tableBlock.tableRows[1].cells.push_back({
		.text = { .text = {
			.text = u"Wide"_q,
			.entities = { EntityInText(EntityType::Italic, 0, 4) },
		} },
		.colspan = 2,
	});
	tableBlock.tableRows[1].cells.push_back({
		.text = { .text = tr::marked(u"End"_q) },
	});
	tableBlock.tableRows[2].cells.push_back({
		.text = { .text = tr::marked(u"Span"_q) },
		.rowspan = 2,
	});
	tableBlock.tableRows[2].cells.push_back({
		.text = { .text = tr::marked(u"Mid"_q) },
	});
	tableBlock.tableRows[2].cells.push_back({
		.text = { .text = tr::marked(u"Tail"_q) },
	});
	tableBlock.tableRows[3].cells.push_back({
		.text = { .text = tr::marked(u"BotMid"_q) },
	});
	tableBlock.tableRows[3].cells.push_back({
		.text = { .text = tr::marked(u"BotEnd"_q) },
	});
	result.page.blocks.push_back(tableBlock);
	result.page.blocks.push_back(PageParagraph(tr::marked(u"After"_q)));

	auto &blocks = result.article.blocks;
	blocks.resize(3);
	SetTextBlock(blocks[0], u"Before"_q, { .block = RootPath(0) });
	auto &laidOutTable = blocks[1];
	laidOutTable.kind = PreparedBlockKind::Table;
	laidOutTable.editBlock = PreparedEditBlockSource{ .path = RootPath(1) };
	laidOutTable.tableColumnWidths = { 40, 40, 40 };
	if (withCaption) {
		SetTextBlock(
			laidOutTable,
			u"Caption"_q,
			{ .kind = PreparedEditLeafKind::BlockText, .block = RootPath(1) });
		laidOutTable.textRect = QRect(0, 30, 100, 20);
	}
	laidOutTable.tableRows.resize(4);
	laidOutTable.tableRows[0].header = true;
	const auto addCell = [&](
			int row,
			int cellIndex,
			int column,
			int colspan,
			int rowspan,
			const QString &text) {
		auto &cell = laidOutTable.tableRows[row].cells.emplace_back();
		SetLeaf(cell.leaf, text);
		cell.column = column;
		cell.colspan = colspan;
		cell.rowspan = rowspan;
		cell.editLeaf = PreparedEditLeafSource{
			.kind = PreparedEditLeafKind::TableCellText,
			.block = RootPath(1),
			.tableRowIndex = row,
			.tableCellIndex = cellIndex,
		};
	};
	addCell(0, 0, 0, 1, 1, u"Alpha"_q);
	addCell(0, 1, 1, 1, 1, QString());
	addCell(0, 2, 2, 1, 1, u"Gamma"_q);
	addCell(1, 0, 0, 2, 1, u"Wide"_q);
	addCell(1, 1, 2, 1, 1, u"End"_q);
	addCell(2, 0, 0, 1, 2, u"Span"_q);
	addCell(2, 1, 1, 1, 1, u"Mid"_q);
	addCell(2, 2, 2, 1, 1, u"Tail"_q);
	addCell(3, 0, 1, 1, 1, u"BotMid"_q);
	addCell(3, 1, 2, 1, 1, u"BotEnd"_q);
	SetTextBlock(blocks[2], u"After"_q, { .block = RootPath(2) });
	CollectSelectableSegments(
		&result.article.blocks,
		&result.article.segments);
	return result;
}

[[nodiscard]] QString TableRichCopyCases() {
	using Kind = RichPage::BlockKind;
	const auto fixture = MakeTableRichFixture(false);
	const auto &segments = fixture.article.segments;
	auto expect = Expect();
	if (!expect.number(u"segments"_q, int(segments.size()), 13)) {
		return expect.result();
	}
	ExpectBlocks(
		expect,
		u"single cell partial"_q,
		RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			{ { 2, 1 }, { 2, 4 } }),
		{ {
			.kind = Kind::Paragraph,
			.text = u"lph"_q,
			.entities = { EntityInText(EntityType::Bold, 0, 3) },
		} });
	ExpectBlocks(
		expect,
		u"single colspan cell"_q,
		RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			{ { 5, 1 }, { 5, 3 } }),
		{ {
			.kind = Kind::Paragraph,
			.text = u"id"_q,
			.entities = { EntityInText(EntityType::Italic, 0, 2) },
		} });
	{
		const auto got = RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			{ { 2, 3 }, { 4, 2 } });
		if (expect.number(u"row with empty blocks"_q, int(got.size()), 1)) {
			expect.number(
				u"row with empty kind"_q,
				int(got[0].kind),
				int(Kind::Table));
			if (expect.number(
					u"row with empty rows"_q,
					int(got[0].tableRows.size()),
					1)) {
				const auto &cells = got[0].tableRows[0].cells;
				if (expect.number(
						u"row with empty cols"_q,
						int(cells.size()),
						3)) {
					expect.text(u"c0"_q, cells[0].text.text.text, u"ha"_q);
					expect.entities(
						u"c0 entities"_q,
						cells[0].text.text.entities,
						{ EntityInText(EntityType::Bold, 0, 2) });
					expect.text(u"c1"_q, cells[1].text.text.text, QString());
					expect.text(u"c2"_q, cells[2].text.text.text, u"Ga"_q);
				}
			}
		}
	}
	{
		const auto got = RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			{ { 5, 0 }, { 8, 2 } });
		if (expect.number(u"colspan rowspan blocks"_q, int(got.size()), 1)) {
			expect.number(
				u"colspan rowspan kind"_q,
				int(got[0].kind),
				int(Kind::Table));
			if (expect.number(
					u"colspan rowspan rows"_q,
					int(got[0].tableRows.size()),
					2)) {
				const auto &r0 = got[0].tableRows[0].cells;
				const auto &r1 = got[0].tableRows[1].cells;
				if (expect.number(u"r0 cells"_q, int(r0.size()), 2)) {
					expect.text(u"r0c0"_q, r0[0].text.text.text, u"Wide"_q);
					expect.number(u"r0c0 colspan"_q, r0[0].colspan, 2);
					expect.text(u"r0c1"_q, r0[1].text.text.text, u"End"_q);
				}
				if (expect.number(u"r1 cells"_q, int(r1.size()), 3)) {
					expect.text(u"r1c0"_q, r1[0].text.text.text, u"Span"_q);
					expect.number(u"r1c0 rowspan clamped"_q, r1[0].rowspan, 1);
					expect.text(u"r1c1"_q, r1[1].text.text.text, u"Mi"_q);
					expect.text(u"r1c2 pad"_q, r1[2].text.text.text, QString());
				}
			}
		}
	}
	ExpectBlocks(
		expect,
		u"before into single cell"_q,
		RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			{ { 0, 2 }, { 2, 3 } }),
		{
			{ .kind = Kind::Paragraph, .text = u"fore"_q },
			{
				.kind = Kind::Paragraph,
				.text = u"Alp"_q,
				.entities = { EntityInText(EntityType::Bold, 0, 3) },
			},
		});
	{
		const auto got = RichPageBlocksForSelectedSegments(
			fixture.page,
			segments,
			{ { 10, 3 }, { 12, 2 } });
		if (expect.number(u"table to after blocks"_q, int(got.size()), 2)) {
			expect.number(u"t0 kind"_q, int(got[0].kind), int(Kind::Table));
			if (expect.number(
					u"t0 rows"_q,
					int(got[0].tableRows.size()),
					1)) {
				const auto &cells = got[0].tableRows[0].cells;
				if (expect.number(u"t0 cols"_q, int(cells.size()), 2)) {
					expect.text(u"t0c0"_q, cells[0].text.text.text, u"Mid"_q);
					expect.text(u"t0c1"_q, cells[1].text.text.text, u"BotEnd"_q);
				}
			}
			expect.number(u"t1 kind"_q, int(got[1].kind), int(Kind::Paragraph));
			expect.text(u"t1 text"_q, got[1].text.text.text, u"Af"_q);
		}
	}
	{
		const auto captioned = MakeTableRichFixture(true);
		const auto &capSegments = captioned.article.segments;
		const auto got = RichPageBlocksForSelectedSegments(
			captioned.page,
			capSegments,
			{ { 0, 2 }, { 5, 3 } });
		if (expect.number(u"captioned blocks"_q, int(got.size()), 2)) {
			expect.text(u"cap b0"_q, got[0].text.text.text, u"fore"_q);
			expect.number(u"cap b1 kind"_q, int(got[1].kind), int(Kind::Table));
			expect.text(u"cap b1 caption"_q, got[1].text.text.text, u"Caption"_q);
			expect.number(
				u"cap b1 rows"_q,
				int(got[1].tableRows.size()),
				1);
		}
		ExpectBlocks(
			expect,
			u"caption only"_q,
			RichPageBlocksForSelectedSegments(
				captioned.page,
				capSegments,
				{ { 1, 2 }, { 1, 5 } }),
			{ { .kind = Kind::Paragraph, .text = u"pti"_q } });
	}
	{
		const auto checkEmptyCellPair = [&](
				const QString &what,
				MarkdownArticleSelection selection,
				const QString &expectedPlain,
				const QString &c0,
				const QString &c1) {
			expect.copy(
				what + u" plain"_q,
				TextForSelectedSegments(segments, selection, nullptr),
				expectedPlain,
				{},
				{});
			const auto got = RichPageBlocksForSelectedSegments(
				fixture.page,
				segments,
				selection);
			if (expect.number(what + u" blocks"_q, int(got.size()), 1)) {
				expect.number(
					what + u" kind"_q,
					int(got[0].kind),
					int(Kind::Table));
				if (expect.number(
						what + u" rows"_q,
						int(got[0].tableRows.size()),
						1)) {
					const auto &cells = got[0].tableRows[0].cells;
					if (expect.number(
							what + u" cols"_q,
							int(cells.size()),
							2)) {
						expect.text(what + u" c0"_q, cells[0].text.text.text, c0);
						expect.text(what + u" c1"_q, cells[1].text.text.text, c1);
						expect.flag(what + u" c0 header"_q, cells[0].header, true);
						expect.flag(what + u" c1 header"_q, cells[1].header, true);
					}
				}
			}
		};
		checkEmptyCellPair(
			u"trailing empty forward"_q,
			{ { 2, 3 }, { 4, 0 } },
			u"ha\t"_q,
			u"ha"_q,
			QString());
		checkEmptyCellPair(
			u"trailing empty reversed"_q,
			{ { 4, 0 }, { 2, 3 } },
			u"ha\t"_q,
			u"ha"_q,
			QString());
		checkEmptyCellPair(
			u"leading empty forward"_q,
			{ { 2, 5 }, { 4, 2 } },
			u"\tGa"_q,
			QString(),
			u"Ga"_q);
		checkEmptyCellPair(
			u"leading empty reversed"_q,
			{ { 4, 2 }, { 2, 5 } },
			u"\tGa"_q,
			QString(),
			u"Ga"_q);
	}
	{
		auto btnPage = RichPage();
		auto btnTable = RichPage::Block();
		btnTable.kind = Kind::Table;
		btnTable.tableRows.resize(1);
		btnTable.tableRows[0].cells.push_back({
			.text = {
				.text = TextWithInlineLinkButton(
					u"See "_q,
					u"Open"_q,
					u"!"_q),
			},
		});
		btnTable.tableRows[0].cells.push_back({
			.text = { .text = tr::marked(u"Date 2026 end"_q) },
		});
		btnPage.blocks.push_back(std::move(btnTable));
		auto btnArticle = Article();
		auto &laid = btnArticle.blocks.emplace_back();
		laid.kind = PreparedBlockKind::Table;
		laid.editBlock = PreparedEditBlockSource{ .path = RootPath(0) };
		laid.tableColumnWidths = { 60, 80 };
		laid.tableRows.resize(1);
		auto &cell = laid.tableRows[0].cells.emplace_back();
		SetLeaf(cell.leaf, u"See Open!"_q);
		cell.column = 0;
		cell.editLeaf = PreparedEditLeafSource{
			.kind = PreparedEditLeafKind::TableCellText,
			.block = RootPath(0),
			.tableRowIndex = 0,
			.tableCellIndex = 0,
		};
		auto &dateCell = laid.tableRows[0].cells.emplace_back();
		SetLeaf(dateCell.leaf, u"Date Dec 30, 2026 end"_q);
		dateCell.column = 1;
		dateCell.editLeaf = PreparedEditLeafSource{
			.kind = PreparedEditLeafKind::TableCellText,
			.block = RootPath(0),
			.tableRowIndex = 0,
			.tableCellIndex = 1,
		};
		CollectSelectableSegments(&btnArticle.blocks, &btnArticle.segments);
		ExpectBlocks(
			expect,
			u"table cell inline button"_q,
			RichPageBlocksForSelectedSegments(
				btnPage,
				btnArticle.segments,
				{ { 1, 5 }, { 1, 7 } },
				[](
						const PreparedEditLeafSource &source,
						MarkdownArticleSelectionPosition position,
						MarkdownArticleTextEdge)
				-> std::optional<MarkdownArticleLeafPoint> {
					return MarkdownArticleLeafPoint{
						.leaf = source,
						.position = 4,
						.labelOffset = position.offset - 4,
					};
				}),
			{ { .kind = Kind::Paragraph, .text = u"pe"_q } });
		ExpectBlocks(
			expect,
			u"table cell date offset"_q,
			RichPageBlocksForSelectedSegments(
				btnPage,
				btnArticle.segments,
				{ { 2, 18 }, { 2, 21 } },
				[](
						const PreparedEditLeafSource &source,
						MarkdownArticleSelectionPosition position,
						MarkdownArticleTextEdge)
				-> std::optional<MarkdownArticleLeafPoint> {
					const auto shifted = (position.offset >= 17)
						? (position.offset - 8)
						: position.offset;
					return MarkdownArticleLeafPoint{
						.leaf = source,
						.position = shifted,
					};
				}),
			{ { .kind = Kind::Paragraph, .text = u"end"_q } });
	}
	return expect.result();
}

[[nodiscard]] const PreparedBlock *FindPreparedLeafInBlocks(
		const std::vector<PreparedBlock> &blocks,
		const PreparedEditLeafSource &source) {
	for (const auto &block : blocks) {
		if (block.editLeaf && (*block.editLeaf == source)) {
			return &block;
		}
		if (const auto nested = FindPreparedLeafInBlocks(
				block.children,
				source)) {
			return nested;
		}
	}
	return nullptr;
}

void SetBlockCopyText(
		std::vector<LaidOutBlock> *blocks,
		PreparedBlockKind kind,
		const QString &copyText) {
	for (auto &block : *blocks) {
		if (block.kind == kind) {
			block.copyText = copyText;
		}
		SetBlockCopyText(&block.children, kind, copyText);
	}
}

[[nodiscard]] QString PreparedCodeEmbedPhotoCases() {
	using Kind = RichPage::BlockKind;
	auto expect = Expect();
	const auto slicePrepared = [](
			const LayoutRun &run,
			const std::vector<SelectableSegment> &segments,
			MarkdownArticleSelection selection) {
		return RichPageBlocksForSelectedSegments(
			*run.content.richPage,
			segments,
			selection,
			[&](
					const PreparedEditLeafSource &source,
					MarkdownArticleSelectionPosition position,
					MarkdownArticleTextEdge edge) {
				return LeafPointForSlice(
					{
						.content = &run.content,
						.segment = FindSegment(&segments, position.segment),
						.block = FindPreparedLeafInBlocks(
							run.content.blocks.blocks,
							source),
					},
					source,
					position.offset,
					edge);
			});
	};
	{
		auto code = RichPage::Block();
		code.kind = Kind::Code;
		code.language = u"cpp"_q;
		code.text.text = tr::marked(u"a\tbcdef"_q);
		auto details = RichPage::Block();
		details.kind = Kind::Details;
		details.open = true;
		details.text.text = tr::marked(u"Summary"_q);
		details.blocks.push_back(std::move(code));
		const auto page = MakePage({ std::move(details) });
		if (auto run = LayoutFresh(expect, u"details code"_q, page, 400)) {
			auto segments = std::vector<SelectableSegment>();
			CollectSelectableSegments(&run->blocks, &segments);
			const auto partial = MarkdownArticleSelection{ { 1, 4 }, { 1, 6 } };
			expect.copy(
				u"code partial plain"_q,
				TextForSelectedSegments(segments, partial, nullptr),
				u"bc"_q,
				{ EntityInText(EntityType::Pre, 0, 2, u"cpp"_q) },
				{});
			const auto partialRich = slicePrepared(*run, segments, partial);
			ExpectBlocks(
				expect,
				u"code partial rich"_q,
				partialRich,
				{ { .kind = Kind::Code, .text = u"bc"_q } });
			if (!partialRich.empty()) {
				expect.text(
					u"code language"_q,
					partialRich[0].language,
					u"cpp"_q);
			}
			const auto acrossTab = MarkdownArticleSelection{ { 1, 0 }, { 1, 6 } };
			expect.copy(
				u"code tab plain"_q,
				TextForSelectedSegments(segments, acrossTab, nullptr),
				u"a\tbc"_q,
				{ EntityInText(EntityType::Pre, 0, 4, u"cpp"_q) },
				{});
			ExpectBlocks(
				expect,
				u"code tab rich"_q,
				slicePrepared(*run, segments, acrossTab),
				{ { .kind = Kind::Code, .text = u"a\tbc"_q } });
		}
	}
	{
		auto embed = RichPage::Block();
		embed.kind = Kind::EmbedPost;
		embed.blocks.push_back(PageParagraph(tr::marked(u"Embedded text"_q)));
		auto list = RichPage::Block();
		list.kind = Kind::List;
		list.listItems.push_back({
			.text = { .text = tr::marked(u"First"_q) },
			.blocks = { std::move(embed) },
		});
		list.listItems.push_back({
			.text = { .text = tr::marked(u"Second"_q) },
		});
		const auto page = MakePage({ std::move(list) });
		if (auto run = LayoutFresh(expect, u"embed in list"_q, page, 400)) {
			auto segments = std::vector<SelectableSegment>();
			CollectSelectableSegments(&run->blocks, &segments);
			const auto intoEmbed = MarkdownArticleSelection{ { 0, 2 }, { 1, 5 } };
			expect.copy(
				u"embed plain"_q,
				TextForSelectedSegments(segments, intoEmbed, nullptr),
				u"rst\nEmbed"_q,
				{},
				{});
			ExpectBlocks(
				expect,
				u"embed unresolvable fails closed"_q,
				slicePrepared(*run, segments, intoEmbed),
				{});
			const auto acrossEmbed = MarkdownArticleSelection{ { 0, 2 }, { 2, 3 } };
			const auto acrossRich = slicePrepared(*run, segments, acrossEmbed);
			if (expect.number(u"across embed blocks"_q, int(acrossRich.size()), 1)) {
				expect.number(
					u"across embed items"_q,
					int(acrossRich[0].listItems.size()),
					2);
				if (acrossRich[0].listItems.size() == 2) {
					expect.text(
						u"across embed item 0"_q,
						acrossRich[0].listItems[0].text.text.text,
						u"rst"_q);
					expect.number(
						u"across embed child kept"_q,
						int(acrossRich[0].listItems[0].blocks.size()),
						1);
					expect.text(
						u"across embed item 1"_q,
						acrossRich[0].listItems[1].text.text.text,
						u"Sec"_q);
				}
			}
		}
	}
	{
		auto photo = RichPage::Block();
		photo.kind = Kind::Photo;
		photo.photoId = 42;
		photo.width = 160;
		photo.height = 120;
		photo.caption.text = {
			.text = u"Nice sunset"_q,
			.entities = { EntityInText(EntityType::Bold, 5, 6) },
		};
		auto list = RichPage::Block();
		list.kind = Kind::List;
		list.listItems.push_back({
			.text = { .text = tr::marked(u"Item"_q) },
			.blocks = { std::move(photo) },
		});
		const auto page = MakePage({ std::move(list) });
		if (auto run = LayoutFresh(expect, u"nested photo"_q, page, 400)) {
			auto segments = std::vector<SelectableSegment>();
			CollectSelectableSegments(&run->blocks, &segments);
			const auto captionOnly = MarkdownArticleSelection{ { 2, 5 }, { 2, 8 } };
			expect.copy(
				u"caption only plain"_q,
				TextForSelectedSegments(segments, captionOnly, nullptr),
				u"sun"_q,
				{},
				{});
			ExpectBlocks(
				expect,
				u"caption only rich"_q,
				slicePrepared(*run, segments, captionOnly),
				{ {
					.kind = Kind::Paragraph,
					.text = u"sun"_q,
					.entities = { EntityInText(EntityType::Bold, 0, 3) },
				} });
			const auto checkPhoto = [&](
					const QString &name,
					MarkdownArticleSelection selection,
					const QString &expectedPlain,
					const EntitiesInText &expectedEntities,
					const QString &expectedCaption) {
				expect.copy(
					name + u" plain"_q,
					TextForSelectedSegments(segments, selection, nullptr),
					expectedPlain,
					expectedEntities,
					{});
				const auto rich = slicePrepared(*run, segments, selection);
				if (expect.number(name + u" blocks"_q, int(rich.size()), 1)) {
					expect.number(
						name + u" kind"_q,
						int(rich[0].kind),
						int(Kind::Photo));
					expect.text(
						name + u" caption"_q,
						rich[0].caption.text.text,
						expectedCaption);
				}
			};
			checkPhoto(
				u"photo partial forward"_q,
				{ { 1, 0 }, { 2, 4 } },
				u"Photo\nNice"_q,
				{},
				u"Nice"_q);
			checkPhoto(
				u"photo partial reversed"_q,
				{ { 2, 4 }, { 1, 0 } },
				u"Photo\nNice"_q,
				{},
				u"Nice"_q);
			checkPhoto(
				u"photo zero caption forward"_q,
				{ { 1, 0 }, { 2, 0 } },
				u"Photo"_q,
				{},
				QString());
			checkPhoto(
				u"photo zero caption reversed"_q,
				{ { 2, 0 }, { 1, 0 } },
				u"Photo"_q,
				{},
				QString());
			checkPhoto(
				u"photo only"_q,
				{ { 1, 0 }, { 1, 1 } },
				u"Photo"_q,
				{},
				QString());
			checkPhoto(
				u"photo full caption"_q,
				{ { 1, 0 }, { 2, 11 } },
				u"Photo\nNice sunset"_q,
				{ EntityInText(EntityType::Bold, 11, 6) },
				u"Nice sunset"_q);
			expect.copy(
				u"photo context copy"_q,
				TextForSegment(segments[1]),
				u"Photo\nNice sunset"_q,
				{ EntityInText(EntityType::Bold, 11, 6) },
				{});
		}
	}
	{
		auto map = RichPage::Block();
		map.kind = Kind::Map;
		map.latitude = 37.7749;
		map.longitude = -122.4194;
		map.zoom = 14;
		map.accessHash = 99;
		map.width = 240;
		map.height = 160;
		map.caption.text = {
			.text = u"Bay bridge"_q,
			.entities = { EntityInText(EntityType::Bold, 4, 6) },
		};
		auto list = RichPage::Block();
		list.kind = Kind::List;
		list.listItems.push_back({
			.text = { .text = tr::marked(u"Item"_q) },
			.blocks = { std::move(map) },
		});
		const auto page = MakePage({ std::move(list) });
		if (auto run = LayoutFresh(expect, u"nested map"_q, page, 400)) {
			const auto mapLabel = u"https://maps.google.com/?q=37.7749,-122.4194"_q;
			SetBlockCopyText(&run->blocks, PreparedBlockKind::Map, mapLabel);
			auto segments = std::vector<SelectableSegment>();
			CollectSelectableSegments(&run->blocks, &segments);
			if (expect.number(u"map segments"_q, int(segments.size()), 3)) {
				expect.number(
					u"map caption parent"_q,
					segments[2].parentSegmentIndex,
					1);
				const auto captionOnly = MarkdownArticleSelection{
					{ 2, 4 },
					{ 2, 10 },
				};
				expect.copy(
					u"map caption only plain"_q,
					TextForSelectedSegments(segments, captionOnly, nullptr),
					u"bridge"_q,
					{ EntityInText(EntityType::Bold, 0, 6) },
					{});
				ExpectBlocks(
					expect,
					u"map caption only rich"_q,
					slicePrepared(*run, segments, captionOnly),
					{ {
						.kind = Kind::Paragraph,
						.text = u"bridge"_q,
						.entities = { EntityInText(EntityType::Bold, 0, 6) },
					} });
				const auto checkMap = [&](
						const QString &name,
						MarkdownArticleSelection selection,
						const QString &expectedPlain,
						const QString &expectedCaption) {
					expect.copy(
						name + u" plain"_q,
						TextForSelectedSegments(segments, selection, nullptr),
						expectedPlain,
						{},
						{});
					const auto rich = slicePrepared(*run, segments, selection);
					if (expect.number(
							name + u" blocks"_q,
							int(rich.size()),
							1)) {
						expect.number(
							name + u" kind"_q,
							int(rich[0].kind),
							int(Kind::Map));
						expect.text(
							name + u" caption"_q,
							rich[0].caption.text.text,
							expectedCaption);
					}
				};
				checkMap(
					u"map partial forward"_q,
					{ { 1, 0 }, { 2, 3 } },
					mapLabel + u"\nBay"_q,
					u"Bay"_q);
				checkMap(
					u"map partial reversed"_q,
					{ { 2, 3 }, { 1, 0 } },
					mapLabel + u"\nBay"_q,
					u"Bay"_q);
				checkMap(
					u"map zero caption"_q,
					{ { 1, 0 }, { 2, 0 } },
					mapLabel,
					QString());
				expect.copy(
					u"map context copy"_q,
					TextForSegment(segments[1]),
					mapLabel + u"\nBay bridge"_q,
					{ EntityInText(EntityType::Bold, mapLabel.size() + 5, 6) },
					{});
			}
		}
	}
	{
		auto album = RichPage::Block();
		album.kind = Kind::GroupedMedia;
		album.mediaItems.push_back({
			.kind = Kind::Photo,
			.photoId = 51,
			.width = 160,
			.height = 120,
		});
		album.mediaItems.push_back({
			.kind = Kind::Video,
			.documentId = 52,
			.width = 160,
			.height = 120,
		});
		album.caption.text = {
			.text = u"Trip memories"_q,
			.entities = { EntityInText(EntityType::Bold, 5, 8) },
		};
		auto list = RichPage::Block();
		list.kind = Kind::List;
		list.listItems.push_back({
			.text = { .text = tr::marked(u"Item"_q) },
			.blocks = { std::move(album) },
		});
		const auto page = MakePage({ std::move(list) });
		if (auto run = LayoutFresh(expect, u"mixed album"_q, page, 400)) {
			const auto albumLabel = u"Album"_q;
			SetBlockCopyText(
				&run->blocks,
				PreparedBlockKind::GroupedMedia,
				albumLabel);
			auto segments = std::vector<SelectableSegment>();
			CollectSelectableSegments(&run->blocks, &segments);
			if (expect.number(u"album segments"_q, int(segments.size()), 3)) {
				expect.number(
					u"album caption parent"_q,
					segments[2].parentSegmentIndex,
					1);
				const auto captionOnly = MarkdownArticleSelection{
					{ 2, 5 },
					{ 2, 13 },
				};
				expect.copy(
					u"album caption only plain"_q,
					TextForSelectedSegments(segments, captionOnly, nullptr),
					u"memories"_q,
					{ EntityInText(EntityType::Bold, 0, 8) },
					{});
				ExpectBlocks(
					expect,
					u"album caption only rich"_q,
					slicePrepared(*run, segments, captionOnly),
					{ {
						.kind = Kind::Paragraph,
						.text = u"memories"_q,
						.entities = { EntityInText(EntityType::Bold, 0, 8) },
					} });
				const auto checkAlbum = [&](
						const QString &name,
						MarkdownArticleSelection selection,
						const QString &expectedPlain,
						const EntitiesInText &expectedEntities,
						const QString &expectedCaption) {
					expect.copy(
						name + u" plain"_q,
						TextForSelectedSegments(segments, selection, nullptr),
						expectedPlain,
						expectedEntities,
						{});
					const auto rich = slicePrepared(*run, segments, selection);
					if (expect.number(
							name + u" blocks"_q,
							int(rich.size()),
							1)) {
						expect.number(
							name + u" kind"_q,
							int(rich[0].kind),
							int(Kind::GroupedMedia));
						expect.number(
							name + u" items"_q,
							int(rich[0].mediaItems.size()),
							2);
						expect.text(
							name + u" caption"_q,
							rich[0].caption.text.text,
							expectedCaption);
					}
				};
				checkAlbum(
					u"album zero caption forward"_q,
					{ { 1, 0 }, { 2, 0 } },
					albumLabel,
					{},
					QString());
				checkAlbum(
					u"album zero caption reversed"_q,
					{ { 2, 0 }, { 1, 0 } },
					albumLabel,
					{},
					QString());
				checkAlbum(
					u"album media only"_q,
					{ { 1, 0 }, { 1, 1 } },
					albumLabel,
					{},
					QString());
				checkAlbum(
					u"album partial forward"_q,
					{ { 1, 0 }, { 2, 4 } },
					albumLabel + u"\nTrip"_q,
					{},
					u"Trip"_q);
				checkAlbum(
					u"album partial reversed"_q,
					{ { 2, 4 }, { 1, 0 } },
					albumLabel + u"\nTrip"_q,
					{},
					u"Trip"_q);
				checkAlbum(
					u"album full caption"_q,
					{ { 1, 0 }, { 2, 13 } },
					albumLabel + u"\nTrip memories"_q,
					{ EntityInText(EntityType::Bold, albumLabel.size() + 6, 8) },
					u"Trip memories"_q);
				expect.copy(
					u"album context copy"_q,
					TextForSegment(segments[1]),
					albumLabel + u"\nTrip memories"_q,
					{ EntityInText(EntityType::Bold, albumLabel.size() + 6, 8) },
					{});
			}
		}
	}
	return expect.result();
}

} // namespace

std::vector<Check> RichCopyChecks() {
	using Kind = RichPage::BlockKind;
	const auto list = ExpectedBlock{
		.kind = Kind::List,
		.items = { u"One"_q, u"Two"_q, u"Three"_q },
	};
	const auto quote = ExpectedBlock{
		.kind = Kind::Quote,
		.nested = u"Quoted"_q,
	};
	const auto trimmedHead = ExpectedBlock{
		.text = u"llo world"_q,
		.entities = {
			EntityInText(EntityType::Bold, 0, 3),
			EntityInText(EntityType::Italic, 4, 5),
		},
	};
	return {
		{ u"rich.same-leaf-trim"_q, SameLeafTrim },
		{
			u"rich.end-trim"_q,
			RichCheck(
				{ { 0, 0 }, { 0, 5 } },
				{ {
					.text = u"Hello"_q,
					.entities = { EntityInText(EntityType::Bold, 0, 5) },
				} }),
		},
		{
			u"rich.list-item-span"_q,
			RichCheck(
				{ { 1, 1 }, { 2, 2 } },
				{ { .kind = Kind::List, .items = { u"ne"_q, u"Tw"_q } } }),
		},
		{
			u"rich.list-to-tail"_q,
			RichCheck(
				{ { 1, 0 }, { 5, 4 } },
				{ list, quote, { .text = u"Tail"_q } }),
		},
		{
			u"rich.nested-source"_q,
			RichCheck(
				{ { 4, 1 }, { 4, 3 } },
				{ { .kind = Kind::Quote, .nested = u"uo"_q } }),
		},
		{
			u"rich.root-step"_q,
			RichCheck({ { 5, 1 }, { 5, 3 } }, { { .text = u"ai"_q } }),
		},
		{
			u"rich.empty-edge-start"_q,
			RichCheck(
				{ { 0, 11 }, { 5, 2 } },
				{ list, quote, { .text = u"Ta"_q } }),
		},
		{
			u"rich.empty-edge-end"_q,
			RichCheck(
				{ { 0, 2 }, { 3, 0 } },
				{
					trimmedHead,
					{ .kind = Kind::List, .items = { u"One"_q, u"Two"_q } },
				}),
		},
		{ u"rich.unresolvable-fallback"_q, UnresolvableFallback },
		{ u"rich.invalid"_q, Invalid },
		{ u"rich.nested-list"_q, NestedListCases },
		{ u"rich.nested-details-and-quote"_q, NestedDetailsAndQuote },
		{
			u"rich.nested-inline-button-and-date-offset"_q,
			NestedInlineButtonAndDateOffset,
		},
		{ u"rich.table-copy"_q, TableRichCopyCases },
		{ u"rich.prepared-code-embed-photo"_q, PreparedCodeEmbedPhotoCases },
		{
			u"search.current-and-other"_q,
			SearchCheck(
				0,
				TextSelection(6, 11),
				{ TextSelection(0, 5), TextSelection(9, 11) }),
		},
		{
			u"search.other-segment"_q,
			SearchCheck(1, std::nullopt, { TextSelection(0, 3) }),
		},
		{ u"search.non-text-and-invalid"_q, SearchNonTextAndInvalid },
		{ u"search.uint16-cap"_q, SearchUint16Cap },
	};
}

} // namespace Iv::Markdown::Tests
