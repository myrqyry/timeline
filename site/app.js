(() => {
  const links = [...document.querySelectorAll('a.shot')];
  const dialog = document.querySelector('#lightbox');
  const image = dialog.querySelector('#lightbox-img');
  const title = dialog.querySelector('#lightbox-title');
  const original = dialog.querySelector('#original');
  let current = 0, opener;
  function display(index) {
    current = (index + links.length) % links.length;
    const link = links[current];
    title.textContent = link.dataset.title;
    image.src = link.href;
    image.alt = link.querySelector('img')?.alt || link.dataset.title;
    original.href = link.href;
  }
  links.forEach((link, i) => link.addEventListener('click', event => {
    if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
    if (!dialog.showModal) return;
    event.preventDefault(); opener = link; display(i); dialog.showModal();
    dialog.querySelector('#close-lightbox').focus();
  }));
  dialog.querySelector('#close-lightbox').addEventListener('click', () => dialog.close());
  dialog.querySelector('#next').addEventListener('click', () => display(current + 1));
  dialog.querySelector('#prev').addEventListener('click', () => display(current - 1));
  dialog.addEventListener('keydown', event => {
    if (event.key === 'ArrowRight' || event.key === 'ArrowLeft') {
      event.preventDefault(); display(current + (event.key === 'ArrowRight' ? 1 : -1));
    }
  });
  dialog.addEventListener('close', () => opener?.focus());
})();
