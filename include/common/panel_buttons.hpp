#pragma once

// While the panel is open its buttons are not for what is under it. Needs
// hid:sys and pm:dmnt. Used by the panel, and by the module when the panel
// could not give them back.
void panel_takes_buttons(bool take);
