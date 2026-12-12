// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

export function confirmAction(link, options) {
  return requestDecision(link, options);
}

export function requestText(link, options) {
  return requestDecision(link, options, true);
}

function requestDecision(link, {title, message, accept = 'Confirm', label = 'Name', value = ''}, textInput = false) {
  const cancelled = textInput ? null : false;
  if (!link.connected) return Promise.resolve(cancelled);
  const dialog = document.createElement('dialog');
  dialog.className = 'editor-dialog';
  dialog.innerHTML = '<h2 data-title></h2><p data-message></p>'+ (textInput ? '<label><span data-label></span><input data-input type="text" autocomplete="off" spellcheck="false"></label>' : '') + '<div class="dialog-actions"><button data-cancel>Cancel</button><button class="primary" data-accept></button></div>';
  const find = selector => dialog.querySelector(selector);
  find('[data-title]').textContent = title;
  find('[data-message]').textContent = message;
  find('[data-accept]').textContent = accept;
  if (textInput) {
    find('[data-label]').textContent = label;
    find('[data-input]').value = value;
    find('[data-input]').addEventListener('keydown', event => {
      if (event.key === 'Enter') { event.preventDefault(); find('[data-accept]').click(); }
    });
  }
  return new Promise((resolve) => {
    let settled = false;
    const finish = accepted => {
      if (settled) return;
      settled = true;
      link.removeEventListener('disconnected', disconnected);
      if (dialog.open) dialog.close();
      dialog.remove();
      resolve(accepted && link.connected ? (textInput ? find('[data-input]').value : true) : cancelled);
    };
    const disconnected = () => finish(false);
    find('[data-cancel]').onclick = () => finish(false);
    find('[data-accept]').onclick = () => finish(true);
    dialog.addEventListener('cancel', event => { event.preventDefault(); finish(false); });
    dialog.addEventListener('close', () => finish(false));
    link.addEventListener('disconnected', disconnected);
    try {
      document.body.append(dialog);
      dialog.showModal();
      find(textInput ? '[data-input]' : '[data-cancel]').focus();
    } catch {
      finish(false);
    }
  });
}
