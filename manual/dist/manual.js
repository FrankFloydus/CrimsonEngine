"use strict";

const field = document.getElementById("manual-search");
const results = document.getElementById("search-results");
const clear = document.getElementById("search-clear");
const search = document.querySelector(".search");
const menu = document.getElementById("topics-toggle");
const nav = document.getElementById("topics");
const links = Array.from(nav.querySelectorAll("a[href^='#']"));
const topics = Array.from(document.querySelectorAll("[data-topic]"));
const searchable = topics.map((topic) => {
  const heading = topic.querySelector("h1, h2, h3").textContent.trim();
  const intro = (topic.querySelector("p")?.textContent || "").trim().replace(/\s+/g, " ");
  return {
    id: topic.id,
    heading,
    intro,
    keywords: topic.dataset.topic.toLowerCase(),
    headingText: heading.toLowerCase(),
    text: topic.textContent.toLowerCase().replace(/\s+/g, " "),
  };
});

function setMenu(open) {
  nav.classList.toggle("open", open);
  menu.setAttribute("aria-expanded", String(open));
}

function dismissSearch() {
  results.hidden = true;
  field.setAttribute("aria-expanded", "false");
}

function updateSearch() {
  const tokens = field.value.toLowerCase().match(/[\p{L}\p{N}]+/gu) || [];
  results.replaceChildren();
  clear.hidden = field.value.length === 0;
  if (!tokens.length) {
    dismissSearch();
    return;
  }
  const matches = searchable.map((topic) => {
    const scores = tokens.map((token) => {
      if (topic.headingText.includes(token)) return 6;
      if (topic.keywords.includes(token)) return 4;
      return topic.text.includes(token) ? 1 : 0;
    });
    return { topic, score: scores.every(Boolean) ? scores.reduce((sum, score) => sum + score, 0) : 0 };
  }).filter((match) => match.score).sort((a, b) => b.score - a.score);
  if (!matches.length) {
    const message = document.createElement("p");
    message.textContent = "No matching topics. Try a control name or a shorter phrase.";
    results.append(message);
  } else {
    const list = document.createElement("ul");
    for (const { topic } of matches.slice(0, 9)) {
      const item = document.createElement("li");
      const link = document.createElement("a");
      const description = document.createElement("small");
      description.textContent = topic.intro.length > 127 ? topic.intro.slice(0, 124) + "…" : topic.intro;
      link.href = "#" + topic.id;
      link.textContent = topic.heading;
      link.append(description);
      item.append(link);
      list.append(item);
    }
    results.append(list);
  }
  results.hidden = false;
  field.setAttribute("aria-expanded", "true");
}

field.addEventListener("input", updateSearch);
field.addEventListener("focus", updateSearch);
clear.addEventListener("click", () => {
  field.value = "";
  updateSearch();
  field.focus();
});
search.addEventListener("submit", (event) => {
  event.preventDefault();
  results.querySelector("a")?.click();
});
results.addEventListener("click", (event) => {
  if (event.target.closest("a")) {
    field.blur();
    dismissSearch();
  }
});
menu.addEventListener("click", () => setMenu(!nav.classList.contains("open")));
nav.addEventListener("click", (event) => {
  if (event.target.closest("a")) setMenu(false);
});
document.addEventListener("click", (event) => {
  if (!search.contains(event.target)) dismissSearch();
  if (!nav.contains(event.target) && !menu.contains(event.target)) setMenu(false);
});
document.addEventListener("keydown", (event) => {
  const inputFocused = event.target instanceof HTMLElement &&
    (event.target.matches("input, textarea, select") || event.target.isContentEditable);
  if (event.key === "/" && !inputFocused && !event.metaKey && !event.ctrlKey && !event.altKey) {
    event.preventDefault();
    field.focus();
    field.select();
  } else if (event.key === "Escape") {
    if (!results.hidden) {
      field.focus();
      dismissSearch();
    } else if (nav.classList.contains("open")) {
      setMenu(false);
      menu.focus();
    }
  } else if (event.key === "ArrowDown" && event.target === field && !results.hidden) {
    const first = results.querySelector("a");
    if (first) {
      event.preventDefault();
      first.focus();
    }
  }
});

let pending = false;
function emphasizeTopic() {
  pending = false;
  const manualHeader = document.querySelector(".masthead").getBoundingClientRect().height;
  let active = topics[0]?.id;
  for (const topic of topics) {
    if (topic.getBoundingClientRect().top <= manualHeader + 90) active = topic.id;
    else break;
  }
  for (const link of links) {
    if (link.hash === "#" + active) link.setAttribute("aria-current", "location");
    else link.removeAttribute("aria-current");
  }
}
window.addEventListener("scroll", () => {
  if (!pending) {
    pending = true;
    window.requestAnimationFrame(emphasizeTopic);
  }
}, { passive: true });
window.addEventListener("hashchange", emphasizeTopic);
window.addEventListener("resize", emphasizeTopic);
emphasizeTopic();
