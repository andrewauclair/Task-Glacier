#include "bugzilla_manager.hpp"
#include "dialogs.hpp"
#include "ui_util.hpp"

#include <wx/bmpbuttn.h>
#include <wx/button.h>
#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/editlbox.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/webrequest.h>

#include <initializer_list>
#include <utility>

namespace
{
	// Creates or changes an instance
	class BugzillaDialog : public wxDialog
	{
	public:
		BugzillaDialog(wxWindow* parent, Core& core)
			: wxDialog(parent, wxID_ANY, "Bugzilla", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
			m_core(&core)
		{
			m_instance = new wxChoice(this, wxID_ANY);
			for (auto&& [name, instance] : core.bugzilla())
			{
				m_instance->Append(to_wx(name));
			}
			m_instance->Append("New...");
			m_instance->SetSelection(0);

			m_name = new wxTextCtrl(this, wxID_ANY);
			m_url = new wxTextCtrl(this, wxID_ANY);
			m_url->SetHint("https://bugzilla.example.com");
			m_username = new wxTextCtrl(this, wxID_ANY);
			m_key = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxTE_PASSWORD);
			m_root = new wxButton(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxBU_LEFT);
			m_root->SetToolTip("Tasks for the bugs are added below this task");
			m_groups = new wxEditableListBox(this, wxID_ANY, "Bugzilla fields, such as target_milestone");

			for (auto&& [button, icon] : std::initializer_list<std::pair<wxBitmapButton*, const char*>>{
				{ m_groups->GetEditButton(), icons::svg::edit },
				{ m_groups->GetNewButton(), icons::svg::add },
				{ m_groups->GetDelButton(), icons::svg::remove },
				{ m_groups->GetUpButton(), icons::svg::up },
				{ m_groups->GetDownButton(), icons::svg::down } })
			{
				button->SetBitmap(icons::get(icon));
			}

			auto* grid = new wxFlexGridSizer(2, wxSize(FromDIP(8), FromDIP(6)));
			grid->AddGrowableCol(1);
			const auto add = [&](const wxString& name, wxWindow* control)
				{
					grid->Add(new wxStaticText(this, wxID_ANY, name), wxSizerFlags().CenterVertical());
					grid->Add(control, wxSizerFlags().Expand());
				};
			add("Instance", m_instance);
			add("Name", m_name);
			add("URL", m_url);
			add("Username", m_username);
			add("API key", m_key);
			add("Parent task", m_root);

			auto* sizer = new wxBoxSizer(wxVERTICAL);
			sizer->Add(grid, wxSizerFlags().Expand().Border(wxALL, 12));
			sizer->Add(new wxStaticText(this, wxID_ANY, "Group tasks by"), wxSizerFlags().Border(wxLEFT | wxRIGHT, 12));
			sizer->Add(m_groups, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxBOTTOM, 12));
			sizer->Add(CreateSeparatedButtonSizer(wxOK | wxCANCEL), wxSizerFlags().Expand().Border(wxALL, 8));
			SetSizerAndFit(sizer);
			SetSize(FromDIP(wxSize(520, 480)));
			CenterOnParent();

			m_instance->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { load(); });
			m_root->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
				{
					if (const auto task = pick_task(this, *m_core, "Parent Task", false))
					{
						set_root(*task);
					}
				});
			Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { save(); }, wxID_OK);

			load();
		}

		std::shared_ptr<BugzillaInfoMessage> result;

	private:
		const BugzillaInstance* selected() const
		{
			// the last one is for a new instance
			if (m_instance->GetSelection() + 1 == static_cast<int>(m_instance->GetCount()))
			{
				return nullptr;
			}
			return &m_core->bugzilla().at(from_wx(m_instance->GetStringSelection()));
		}

		void load()
		{
			const auto* instance = selected();

			// the name is what identifies the instance, it can't be changed later
			m_name->SetValue(instance ? to_wx(instance->bugzillaName) : wxString("Bugzilla"));
			m_name->Enable(!instance);
			m_url->SetValue(instance ? to_wx(instance->bugzillaURL) : wxString());
			m_username->SetValue(instance ? to_wx(instance->bugzillaUsername) : wxString());
			m_key->SetValue(instance ? to_wx(instance->bugzillaApiKey) : wxString());
			set_root(instance ? instance->bugzillaRootTaskID : NO_PARENT);

			wxArrayString groups;
			if (instance)
			{
				for (const std::string& group : instance->bugzillaGroupTasksBy)
				{
					groups.Add(to_wx(group));
				}
			}
			m_groups->SetStrings(groups);
		}

		void set_root(TaskID id)
		{
			const Task* task = find_task(*m_core, id);
			m_rootID = task ? id : NO_PARENT;
			m_root->SetLabel(task ? wxControl::EscapeMnemonics(task_path(*m_core, *task)) : wxString("Select..."));
		}

		void save()
		{
			const auto value = [](const wxTextCtrl* text) { return text->GetValue().Strip(wxString::both); };

			wxString url = value(m_url);
			while (url.EndsWith("/", &url)) {}

			wxString error;

			if (value(m_name).empty())
			{
				error = "Enter a name.";
			}
			else if (!selected() && m_core->bugzilla().contains(from_wx(value(m_name))))
			{
				error = "There is already an instance with that name.";
			}
			else if (!url.StartsWith("http://") && !url.StartsWith("https://"))
			{
				error = "The URL has to start with https:// or http://";
			}
			else if (value(m_username).empty())
			{
				error = "Enter your Bugzilla username, it's used to find your bugs.";
			}
			else if (m_rootID == NO_PARENT)
			{
				error = "Select the task to add the bugs to.";
			}

			if (!error.empty())
			{
				wxMessageBox(error, GetTitle(), wxOK | wxICON_WARNING, this);
				return;
			}

			const auto* instance = selected();

			result = std::make_shared<BugzillaInfoMessage>(instance ? instance->instanceID : BugzillaInstanceID(0), from_wx(value(m_name)), from_wx(url), from_wx(value(m_key)));
			result->username = from_wx(value(m_username));
			result->rootTaskID = m_rootID;

			if (instance)
			{
				result->labelToField = instance->bugzillaLabelToField;
			}

			wxArrayString groups;
			m_groups->GetStrings(groups);

			for (const wxString& group : groups)
			{
				if (!group.Strip(wxString::both).empty())
				{
					result->groupTasksBy.push_back(from_wx(group.Strip(wxString::both)));
				}
			}
			EndModal(wxID_OK);
		}

		Core* m_core;
		TaskID m_rootID = NO_PARENT;

		wxChoice* m_instance;
		wxTextCtrl* m_name;
		wxTextCtrl* m_url;
		wxTextCtrl* m_username;
		wxTextCtrl* m_key;
		wxButton* m_root;
		wxEditableListBox* m_groups;
	};
}

BugzillaManager::BugzillaManager(wxWindow* parent, Core& core) : m_parent(parent), m_core(&core)
{
}

void BugzillaManager::refresh()
{
	if (m_core->bugzilla().empty())
	{
		configure();
		return;
	}
	run(std::make_shared<RequestMessage>(PacketType::BUGZILLA_REFRESH, m_core->next_id()));
}

void BugzillaManager::configure()
{
	BugzillaDialog dialog(m_parent, *m_core);

	if (dialog.ShowModal() == wxID_OK)
	{
		run(dialog.result);
	}
}

std::optional<BugzillaManager::Bug> BugzillaManager::find_bug(TaskID task) const
{
	for (auto&& [name, instance] : m_core->bugzilla())
	{
		for (auto&& [bug, bugTask] : instance.bugToTaskID)
		{
			if (bugTask == task)
			{
				return Bug{ bug, to_wx(instance.bugzillaURL) + wxString::Format("/show_bug.cgi?id=%d", bug) };
			}
		}
	}
	return std::nullopt;
}

void BugzillaManager::run(std::shared_ptr<Message> message)
{
	if (busy())
	{
		wxMessageBox("Bugzilla is already being refreshed.", "Bugzilla", wxOK | wxICON_INFORMATION, m_parent);
		return;
	}

	if (on_status)
	{
		on_status("Refreshing Bugzilla...");
	}

	const auto started = m_core->now();

	// the session has to be created on this thread
	m_background.run([session = wxWebSessionSync::GetDefault(), addresses = m_core->bugzilla_addresses(*message)]() mutable
		{
			Downloads downloads;

			for (const std::string& address : addresses)
			{
				auto request = session.CreateRequest(to_wx(address));
				request.SetTimeouts(10 * 1000, 60 * 1000);

				const auto result = request.Execute();
				const auto response = request.GetResponse();

				// Bugzilla also explains errors, such as an invalid API key, with JSON. the core will report those
				const wxString text = response.IsOk() ? response.AsString() : wxString();

				if (result.state != wxWebRequest::State_Completed && !text.Strip(wxString::leading).StartsWith("{"))
				{
					// the rest would fail in the same way
					downloads.error = result.error;
					break;
				}
				downloads.responses[address] = from_wx(text);
			}
			return downloads;
		},
		[this, message, started](std::future<Downloads> result)
		{
			Downloads downloads;

			try
			{
				downloads = result.get();
			}
			catch (const std::exception& e)
			{
				downloads.error = error_message(e);
			}

			// even without any downloads, because this also saves the configuration
			auto error = m_core->bugzilla_request(*message, std::move(downloads.responses), started);

			if (error && !downloads.error.empty())
			{
				*error += "\n\n" + from_wx(downloads.error);
			}

			if (on_status)
			{
				on_status(error ? wxString("Bugzilla refresh failed") : "Bugzilla refreshed " + wxDateTime::Now().Format("%I:%M %p"));
			}
			show_error(m_parent, error);
		});
}
